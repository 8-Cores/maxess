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
#include <time.h>
#include <unistd.h>

#define DEVICE "/dev/phmeop"
#define OP_READ_MEM 0x801
#define OP_MODULE_BASE 0x803
#define MAX_SCAN 10000u
#define MAX_PLAYERS 96u
#define STRIDE 0x10u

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

#define PLAYER_ROOT_TRANSFORM 0x38u
#define PLAYER_SHADOW_STATE 0x1DB8u
#define SHADOW_A 0x1Cu
#define SHADOW_B 0x28u
#define MANAGED_NATIVE 0x08u
#define NATIVE_HIERARCHY 0x1Cu
#define NATIVE_INDEX 0x20u
#define HIERARCHY_MATRIX_LIST 0x18u
#define HIERARCHY_PARENT_LIST 0x1Cu
#define RECORD_STRIDE 0x30u

typedef struct { pid_t pid; char *name; uintptr_t base; } ModuleBase;
typedef struct { pid_t pid; uintptr_t addr; void *buffer; size_t size; } CopyMemory;

static int fd=-1;
static pid_t target_pid=-1;

static int ptr_ok(uint32_t p) {
    return p>=0x10000u && p<0xF0000000u && !(p&3u);
}
static int read_mem(uintptr_t a, void *out, size_t n) {
    CopyMemory q={0};
    q.pid=target_pid; q.addr=a; q.buffer=out; q.size=n;
    errno=0;
    int r=ioctl(fd,OP_READ_MEM,&q);
    return r==(int)n;
}
static int r32(uintptr_t a,uint32_t *v) { *v=0; return read_mem(a,v,4); }
static int r8(uintptr_t a,uint8_t *v) { *v=0; return read_mem(a,v,1); }

static pid_t find_pid(void) {
    FILE *f=popen("ps -A -o PID,NAME","r");
    if(!f) return -1;
    char line[512],name[256]; int p; pid_t found=-1;
    while(fgets(line,sizeof(line),f)) {
        if(sscanf(line,"%d %255s",&p,name)!=2) continue;
        if(!strcmp(name,"com.dts.freefireth") ||
           !strncmp(name,"com.dts.freefireth:",19)) { found=(pid_t)p; break; }
    }
    pclose(f); return found;
}
static int module_base(const char *name,uintptr_t *base) {
    ModuleBase q={0}; q.pid=target_pid; q.name=(char*)name;
    errno=0;
    int r=ioctl(fd,OP_MODULE_BASE,&q);
    if(r!=0 || !q.base) return 0;
    *base=q.base; return 1;
}
static int read_cstr(uint32_t p,char *out,size_t cap) {
    if(p<0x10000u || p>=0xF0000000u || cap<2) return 0;
    for(size_t i=0;i<cap-1;i++) {
        char c=0;
        if(!read_mem((uintptr_t)p+i,&c,1)) return 0;
        out[i]=c;
        if(!c) return 1;
    }
    out[cap-1]=0; return 1;
}
static int resolve_dict(uintptr_t il2cpp,uint32_t *entries,uint32_t *length,
                        uint32_t *dict_count) {
    uint32_t got=0,klass=0,statics=0,match=0,dict=0;
    uint64_t slot=(uint64_t)il2cpp+GF_GOT_RVA;
    uint64_t cell=(uint64_t)il2cpp+GF_TYPEINFO_RVA;
    if(slot>UINT32_MAX || cell>UINT32_MAX ||
       !r32((uintptr_t)slot,&got) || got!=(uint32_t)cell ||
       !r32(got,&klass) || !ptr_ok(klass) ||
       !r32((uintptr_t)klass+CLASS_STATIC_FIELDS,&statics) || !ptr_ok(statics) ||
       !r32((uintptr_t)statics+CURRENT_MATCH_GAME,&match) || !ptr_ok(match) ||
       !r32((uintptr_t)match+MATCH_REPLICATION_DICT,&dict) || !ptr_ok(dict) ||
       !r32((uintptr_t)dict+DICT_ENTRIES,entries) || !ptr_ok(*entries) ||
       !r32((uintptr_t)dict+DICT_COUNT,dict_count) ||
       !r32((uintptr_t)*entries+ARRAY_LENGTH,length) ||
       *dict_count>*length || *length>MAX_SCAN) return 0;
    return 1;
}
static int is_player_network(uint32_t obj) {
    uint32_t klass=0,namep=0;
    char name[64]={0};
    return ptr_ok(obj) && r32(obj,&klass) && ptr_ok(klass) &&
        r32((uintptr_t)klass+CLASS_NAME,&namep) &&
        read_cstr(namep,name,sizeof(name)) &&
        !strcmp(name,"PlayerNetwork");
}
static int read_root_record(uint32_t player,float xyz[3],int32_t *parent,
                            uint32_t *managed_out,uint32_t *native_out,
                            uint32_t *index_out,uint8_t raw[RECORD_STRIDE]) {
    uint32_t managed=0,native=0,hier=0,index=0,list=0,parents=0,praw=0;
    if(!r32((uintptr_t)player+PLAYER_ROOT_TRANSFORM,&managed) || !ptr_ok(managed) ||
       !r32((uintptr_t)managed+MANAGED_NATIVE,&native) || !ptr_ok(native) ||
       !r32((uintptr_t)native+NATIVE_HIERARCHY,&hier) || !ptr_ok(hier) ||
       !r32((uintptr_t)native+NATIVE_INDEX,&index) || index>=8192u ||
       !r32((uintptr_t)hier+HIERARCHY_MATRIX_LIST,&list) || !ptr_ok(list) ||
       !r32((uintptr_t)hier+HIERARCHY_PARENT_LIST,&parents) || !ptr_ok(parents))
        return 0;
    uint64_t ra=(uint64_t)list+(uint64_t)index*RECORD_STRIDE;
    uint64_t pa=(uint64_t)parents+(uint64_t)index*4u;
    if(ra>UINT32_MAX || pa>UINT32_MAX ||
       !read_mem((uintptr_t)ra,raw,RECORD_STRIDE) ||
       !r32((uintptr_t)pa,&praw)) return 0;
    memcpy(&xyz[0],raw+0,4); memcpy(&xyz[1],raw+4,4); memcpy(&xyz[2],raw+8,4);
    if(!isfinite(xyz[0]) || !isfinite(xyz[1]) || !isfinite(xyz[2])) return 0;
    uint32_t mc=0,nc=0,ic=0;
    if(!r32((uintptr_t)player+PLAYER_ROOT_TRANSFORM,&mc) || mc!=managed ||
       !r32((uintptr_t)managed+MANAGED_NATIVE,&nc) || nc!=native ||
       !r32((uintptr_t)native+NATIVE_INDEX,&ic) || ic!=index) return 0;
    *parent=(int32_t)praw; *managed_out=managed; *native_out=native; *index_out=index;
    return 1;
}
static float segment_error(const float p[3],const float a[3],const float b[3],
                           float *t_out) {
    float d[3]={b[0]-a[0],b[1]-a[1],b[2]-a[2]};
    float q[3]={p[0]-a[0],p[1]-a[1],p[2]-a[2]};
    float dd=d[0]*d[0]+d[1]*d[1]+d[2]*d[2];
    float t=dd>1e-8f?(q[0]*d[0]+q[1]*d[1]+q[2]*d[2])/dd:0.0f;
    if(t<0) t=0;
    if(t>1) t=1;
    float e[3]={q[0]-t*d[0],q[1]-t*d[1],q[2]-t*d[2]};
    *t_out=t;
    return sqrtf(e[0]*e[0]+e[1]*e[1]+e[2]*e[2]);
}
static void sample_once(void) {
    target_pid=find_pid();
    if(target_pid<=0) { puts("STATUS,TARGET_MISSING"); return; }
    fd=open(DEVICE,O_RDWR);
    if(fd<0) { printf("STATUS,DRIVER_OPEN_FAIL,%d\n",errno); return; }
    uintptr_t il2cpp=0;
    uint32_t entries=0,length=0,count=0;
    if(!module_base("libil2cpp.so",&il2cpp) ||
       !resolve_dict(il2cpp,&entries,&length,&count)) {
        puts("STATUS,CONTEXT_FAIL"); close(fd); fd=-1; return;
    }
    printf("FRAME,pid=%d,dict_count=%u,array_length=%u\n",
           target_pid,count,length);
    puts("ENTITY,index,player,shadow,root_managed,root_native,transform_index,parent,"
         "root_candidate_x,root_candidate_y,root_candidate_z,shadowA_x,shadowA_y,shadowA_z,shadowB_x,shadowB_y,shadowB_z,"
         "segment_t,segment_error,raw48");
    unsigned emitted=0;
    for(uint32_t i=0;i<length && i<MAX_SCAN && emitted<MAX_PLAYERS;i++) {
        uint64_t ea=(uint64_t)entries+ARRAY_DATA+(uint64_t)i*STRIDE;
        if(ea>UINT32_MAX) break;
        uint32_t hash=0,obj=0;
        if(!r32((uintptr_t)ea+ENTRY_HASH,&hash) || (int32_t)hash<0 ||
           !r32((uintptr_t)ea+ENTRY_VALUE,&obj) || !is_player_network(obj)) continue;

        uint32_t shadow=0;
        float a[3]={NAN,NAN,NAN},b[3]={NAN,NAN,NAN},root[3]={NAN,NAN,NAN};
        uint8_t raw[RECORD_STRIDE]={0};
        int32_t parent=INT32_MIN;
        uint32_t managed=0,native=0,tindex=0;
        int shadow_ok=r32((uintptr_t)obj+PLAYER_SHADOW_STATE,&shadow) && ptr_ok(shadow) &&
            read_mem((uintptr_t)shadow+SHADOW_A,a,12) &&
            read_mem((uintptr_t)shadow+SHADOW_B,b,12);
        int root_ok=read_root_record(obj,root,&parent,&managed,&native,&tindex,raw);
        if(!root_ok) continue;
        float t=NAN,err=NAN;
        if(shadow_ok && isfinite(a[0]) && isfinite(a[1]) && isfinite(a[2]) &&
           isfinite(b[0]) && isfinite(b[1]) && isfinite(b[2]))
            err=segment_error(root,a,b,&t);
        printf("ENTITY,%u,0x%08x,0x%08x,0x%08x,0x%08x,%u,%d,"
               "%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.5f,%.6f,",
               i,obj,shadow,managed,native,tindex,parent,
               root[0],root[1],root[2],
               a[0],a[1],a[2],b[0],b[1],b[2],t,err);
        for(unsigned k=0;k<RECORD_STRIDE;k++) printf("%02x",raw[k]);
        putchar('\n');
        emitted++;
    }
    printf("END,entities=%u\n",emitted);
    fflush(stdout);
    close(fd); fd=-1;
}
int main(void) {
    puts("PROBE,ROOT_TRANSFORM_VS_REPLICATION_SHADOW_AB,READ_ONLY");
    for(unsigned frame=0;frame<120;frame++) {
        sample_once();
        usleep(100000);
    }
    return 0;
}
