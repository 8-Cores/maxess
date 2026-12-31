/*
 * local_controller_dimensions_sampler.c
 * Bounded read-only sampler of the local player's legacy CharacterController.
 * Re-resolves the local PlayerNetwork each sample; reads height +0x64,
 * radius +0x68, center XYZ +0x6C..+0x74. No Unity calls or memory writes.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define DEVICE "/dev/phmeop"
#define OP_READ_MEM 0x801
#define OP_MODULE_BASE 0x803

#define GF_GOT_RVA 0x0A150120u
#define GF_TYPEINFO_RVA 0x0A3E7334u
#define CLASS_STATIC_FIELDS 0x5Cu
#define CLASS_NAME 0x08u
#define CURRENT_MATCH_GAME 0x04u
#define MATCH_REPLICATION_DICT 0x6Cu
#define DICT_ENTRIES 0x0Cu
#define DICT_COUNT 0x10u
#define ARRAY_LENGTH 0x0Cu
#define ARRAY_DATA 0x10u
#define ENTRY_HASH 0x00u
#define ENTRY_VALUE 0x0Cu
#define ENTRY_STRIDE 0x10u
#define MAX_SCAN 10000u

#define PLAYER_AVATAR_MANAGER 0x544u
#define AVATAR_MANAGER_AVATAR 0xA8u
#define AVATAR_UMA_DATA 0x14u
#define UMA_LOCAL 0x58u
#define PLAYER_CHARACTER_CONTROLLER 0x388u
#define PLAYER_HEIGHT_OVERRIDE_FLAG 0xB10u
#define PLAYER_HEIGHT_OVERRIDE 0xB14u
#define PLAYER_CENTER_Y_OVERRIDE 0xB18u
#define MANAGED_NATIVE 0x08u

#define ICALL_RADIUS_SLOT_RVA 0x0A5C16B8u
#define NATIVE_HEIGHT 0x64u
#define NATIVE_RADIUS 0x68u
#define NATIVE_CENTER_X 0x6Cu
#define SAMPLE_COUNT 30u
#define SAMPLE_DELAY_US 250000u

typedef struct {
    pid_t pid;
    char *name;
    uintptr_t base;
} ModuleBase;
typedef struct {
    pid_t pid;
    uintptr_t addr;
    void *buffer;
    size_t size;
} CopyMemory;

static int g_fd = -1;
static pid_t g_pid = -1;

static int read_mem(uintptr_t address, void *out, size_t size) {
    CopyMemory q;
    memset(&q, 0, sizeof(q));
    q.pid = g_pid; q.addr = address; q.buffer = out; q.size = size;
    errno = 0;
    int r = ioctl(g_fd, OP_READ_MEM, &q);
    if (r != (int)size) {
        fprintf(stderr, "READ_FAIL,0x%08" PRIxPTR ",%zu,%d,%d\n",
                address, size, r, errno);
        return 0;
    }
    return 1;
}
static int ru32(uintptr_t a, uint32_t *v) {
    *v = 0; return read_mem(a, v, sizeof(*v));
}
static int ru8(uintptr_t a, uint8_t *v) {
    *v = 0; return read_mem(a, v, sizeof(*v));
}
static int rf32(uintptr_t a, float *v) {
    *v = NAN; return read_mem(a, v, sizeof(*v));
}
static int valid_ptr(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u && (p & 3u) == 0;
}
static pid_t find_pid(void) {
    FILE *f = popen("ps -A -o PID,NAME", "r");
    if (!f) return -1;
    char line[512], name[256];
    int pid = 0; pid_t found = -1;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%d %255s", &pid, name) != 2) continue;
        if (!strcmp(name, "com.dts.freefireth") ||
            !strncmp(name, "com.dts.freefireth:", 19)) {
            found = (pid_t)pid; break;
        }
    }
    pclose(f); return found;
}
static int module_base(const char *name, uintptr_t *base) {
    ModuleBase q;
    memset(&q, 0, sizeof(q));
    q.pid = g_pid; q.name = (char *)name;
    errno = 0;
    int r = ioctl(g_fd, OP_MODULE_BASE, &q);
    if (r != 0 || !q.base) {
        fprintf(stderr, "MODULE_BASE_FAIL,%s,%d,%d\n", name, r, errno);
        return 0;
    }
    *base = q.base;
    printf("MODULE_BASE_%s,0x%08" PRIxPTR "\n", name, *base);
    return 1;
}
static int read_string(uint32_t p, char *out, size_t cap) {
    if (p < 0x10000u || p >= 0xF0000000u || cap < 2) return 0;
    for (size_t i=0; i<cap-1; ++i) {
        char c = 0;
        if (!read_mem((uintptr_t)p+i, &c, 1)) return 0;
        out[i] = c;
        if (!c) return 1;
    }
    out[cap-1] = 0; return 1;
}
static int is_local_player(uint32_t player, uint8_t *local) {
    uint32_t am=0, avatar=0, uma=0;
    return ru32((uintptr_t)player+PLAYER_AVATAR_MANAGER,&am) &&
           valid_ptr(am) &&
           ru32((uintptr_t)am+AVATAR_MANAGER_AVATAR,&avatar) &&
           valid_ptr(avatar) &&
           ru32((uintptr_t)avatar+AVATAR_UMA_DATA,&uma) &&
           valid_ptr(uma) &&
           ru8((uintptr_t)uma+UMA_LOCAL,local);
}
static void print_map_for(uintptr_t address) {
    char path[64], line[1024], perms[8], mapname[512];
    snprintf(path,sizeof(path),"/proc/%d/maps",g_pid);
    FILE *f=fopen(path,"r");
    if(!f){printf("NATIVE_POINTER_MAP,UNAVAILABLE\n");return;}
    while(fgets(line,sizeof(line),f)){
        unsigned long lo=0,hi=0; mapname[0]=0;
        if(sscanf(line,"%lx-%lx %7s %*s %*s %*s %511[^\n]",
                  &lo,&hi,perms,mapname)<3) continue;
        if(address>=(uintptr_t)lo && address<(uintptr_t)hi){
            printf("NATIVE_POINTER_MAP,%s,%s\n",perms,
                   mapname[0]?mapname:"[anonymous]");
            fclose(f); return;
        }
    }
    fclose(f); printf("NATIVE_POINTER_MAP,NOT_MAPPED\n");
}
static int resolve_match(uintptr_t il2cpp, uint32_t *entries,
                         uint32_t *count, uint32_t *length) {
    uint32_t got=0, klass=0, statics=0, match=0, dict=0;
    uint64_t slot=(uint64_t)il2cpp+GF_GOT_RVA;
    uint64_t cell=(uint64_t)il2cpp+GF_TYPEINFO_RVA;
    if(slot>UINT32_MAX || cell>UINT32_MAX ||
       !ru32((uintptr_t)slot,&got) || got!=(uint32_t)cell ||
       !ru32(got,&klass) || !valid_ptr(klass) ||
       !ru32((uintptr_t)klass+CLASS_STATIC_FIELDS,&statics) ||
       !valid_ptr(statics) ||
       !ru32((uintptr_t)statics+CURRENT_MATCH_GAME,&match) ||
       !valid_ptr(match) ||
       !ru32((uintptr_t)match+MATCH_REPLICATION_DICT,&dict) ||
       !valid_ptr(dict) ||
       !ru32((uintptr_t)dict+DICT_ENTRIES,entries) ||
       !valid_ptr(*entries) ||
       !ru32((uintptr_t)dict+DICT_COUNT,count) ||
       !ru32((uintptr_t)*entries+ARRAY_LENGTH,length) ||
       *count>*length || *length>MAX_SCAN) return 0;
    return 1;
}
static int get_local(uint32_t entries, uint32_t length,
                     uint32_t *player, uint32_t *dict_index) {
    unsigned found=0;
    for(uint32_t i=0;i<length && i<MAX_SCAN;i++){
        uint64_t e=(uint64_t)entries+ARRAY_DATA+(uint64_t)i*ENTRY_STRIDE;
        if(e>UINT32_MAX) break;
        uint32_t hash=0,obj=0,klass=0,namep=0;
        if(!ru32((uintptr_t)e+ENTRY_HASH,&hash) || (int32_t)hash<0 ||
           !ru32((uintptr_t)e+ENTRY_VALUE,&obj) || !valid_ptr(obj) ||
           !ru32(obj,&klass) || !valid_ptr(klass) ||
           !ru32((uintptr_t)klass+CLASS_NAME,&namep)) continue;
        char name[64]={0};
        if(!read_string(namep,name,sizeof(name)) ||
           strcmp(name,"PlayerNetwork")) continue;
        uint8_t local=0;
        if(!is_local_player(obj,&local) || !local) continue;
        *player=obj; *dict_index=i; found++;
    }
    return found==1;
}
static void print_radius_cache(uintptr_t il2cpp, uintptr_t unity) {
    uint64_t slot=(uint64_t)il2cpp+ICALL_RADIUS_SLOT_RVA;
    uint32_t target=0;
    printf("RADIUS_ICALL_CACHE_SLOT_RVA,0x%08x\n",ICALL_RADIUS_SLOT_RVA);
    if(slot>UINT32_MAX || !ru32((uintptr_t)slot,&target)){
        printf("RADIUS_ICALL_CACHE_STATUS,READ_FAILED\n"); return;
    }
    printf("RADIUS_ICALL_CACHE_STATUS,READ_OK\n");
    printf("RADIUS_ICALL_FUNCTION_POINTER,0x%08x\n",target);
    if(!target){printf("RADIUS_ICALL_STATE,NOT_RESOLVED_OR_NOT_CACHED\n");return;}
    if((uintptr_t)target>=unity)
        printf("RADIUS_ICALL_LIBUNITY_DELTA,0x%08" PRIxPTR "\n",
               (uintptr_t)target-unity);
    else
        printf("RADIUS_ICALL_LIBUNITY_DELTA,BELOW_BASE_OR_OTHER_MODULE\n");
    print_map_for((uintptr_t)target);
}
int main(void) {
    printf("TEST,LOCAL_CONTROLLER_DIMENSIONS_SAMPLER\n");
    printf("MODE,READ_ONLY_LOCAL_PLAYER_ONLY\n");
    printf("TARGET_PACKAGE,com.dts.freefireth\n");
    printf("SAMPLES,%u\nINTERVAL_MS,250\n",SAMPLE_COUNT);
    g_pid=find_pid();
    if(g_pid<=0){fprintf(stderr,"TARGET_NOT_FOUND\n");return 1;}
    printf("PID,%d\n",g_pid);
    g_fd=open(DEVICE,O_RDWR);
    if(g_fd<0){fprintf(stderr,"DRIVER_OPEN_FAIL,%d,%s\n",errno,strerror(errno));return 1;}
    uintptr_t il2cpp=0,unity=0;
    if(!module_base("libil2cpp.so",&il2cpp) ||
       !module_base("libunity.so",&unity)){close(g_fd);return 1;}
    print_radius_cache(il2cpp,unity);

    unsigned good=0;
    for(unsigned s=0;s<SAMPLE_COUNT;s++){
        uint32_t entries=0,count=0,length=0,player=0,index=0;
        uint8_t use_physical=0,override_active=0;
        uint32_t legacy=0,native=0;
        float override_h=NAN,override_cy=NAN;
        int ok=resolve_match(il2cpp,&entries,&count,&length) &&
               get_local(entries,length,&player,&index) &&
               ru8((uintptr_t)player+0x1C0,&use_physical) &&
               ru32((uintptr_t)player+PLAYER_CHARACTER_CONTROLLER,&legacy) &&
               ru8((uintptr_t)player+PLAYER_HEIGHT_OVERRIDE_FLAG,&override_active) &&
               rf32((uintptr_t)player+PLAYER_HEIGHT_OVERRIDE,&override_h) &&
               rf32((uintptr_t)player+PLAYER_CENTER_Y_OVERRIDE,&override_cy) &&
               valid_ptr(legacy) &&
               ru32((uintptr_t)legacy+MANAGED_NATIVE,&native) &&
               valid_ptr(native);
        if(!ok){
            printf("SAMPLE,%u,STATUS,LOCAL_OR_CONTROLLER_READ_FAILED\n",s+1);
            usleep(SAMPLE_DELAY_US);
            continue;
        }
        float h=NAN,r=NAN,cx=NAN,cy=NAN,cz=NAN;
        int hr=rf32((uintptr_t)native+NATIVE_HEIGHT,&h);
        int rr=rf32((uintptr_t)native+NATIVE_RADIUS,&r);
        int cr=rf32((uintptr_t)native+NATIVE_CENTER_X,&cx) &&
               rf32((uintptr_t)native+NATIVE_CENTER_X+4,&cy) &&
               rf32((uintptr_t)native+NATIVE_CENTER_X+8,&cz);
        printf("SAMPLE,%u,STATUS,%s\n",s+1,(hr&&rr&&cr)?"READ_OK":"PARTIAL");
        printf("SAMPLE,%u,PLAYER,0x%08x,WRAPPER,0x%08x,NATIVE,0x%08x,INDEX,%u\n",
               s+1,player,legacy,native,index);
        printf("SAMPLE,%u,USE_PHYSICAL_CCT,%u,HEIGHT_OVERRIDE_ACTIVE,%u\n",
               s+1,use_physical,override_active);
        printf("SAMPLE,%u,NATIVE_HEIGHT,%s,%.7g\n",s+1,hr?"OK":"FAIL",h);
        printf("SAMPLE,%u,NATIVE_RADIUS,%s,%.7g\n",s+1,rr?"OK":"FAIL",r);
        printf("SAMPLE,%u,NATIVE_CENTER,%s,%.7g,%.7g,%.7g\n",
               s+1,cr?"OK":"FAIL",cx,cy,cz);
        if(override_active)
            printf("SAMPLE,%u,PLAYER_OVERRIDE_HEIGHT_CENTER_Y,%.7g,%.7g\n",
                   s+1,override_h,override_cy);
        if(hr&&rr&&cr&&isfinite(h)&&isfinite(r)&&isfinite(cx)&&
           isfinite(cy)&&isfinite(cz)&&h>0.0f&&r>0.0f&&h<5.0f&&r<2.0f)
            good++;
        usleep(SAMPLE_DELAY_US);
    }
    printf("VALID_NATIVE_DIMENSION_SAMPLES,%u\n",good);
    printf("NOTE,NO_POSTURE_LABELS_ARE_INFERRED\n");
    printf("NOTE,USE_PHYSICAL_CCT_SAMPLES_REQUIRE_SEPARATE_PHYSICAL_CCT_PATH\n");
    printf("NO_ENGINE_CALLS,YES\nNO_WRITES_HOOKS_PATCHES,YES\n");
    printf("TEST_STATUS,READ_ONLY_COMPLETE\n");
    close(g_fd); return 0;
}
