/*
 * camera_viewport_state_probe.c
 * Read-only TH ARM32 Camera viewport-state snapshot.
 *
 * Reads NativeCamera+0x3B4 as four raw float32 values and records nearby
 * raw context words used by the recovered pixelRect path. Context words are
 * deliberately left semantically unnamed. No writes or target calls.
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
#define STATIC_FIELDS_OFF 0x5Cu
#define CURRENT_MATCH_OFF 0x04u
#define CAMERA_MANAGER_OFF 0x78u
#define MANAGER_CAMERA_OFF 0x10u
#define CAMERA_NATIVE_OFF 0x08u
#define VIEWPORT_RECT_OFF 0x3B4u

typedef struct { pid_t pid; uintptr_t addr; void *buffer; size_t size; } CopyMemory;
typedef struct { pid_t pid; char *name; uintptr_t base; } ModuleBase;
static int fd = -1;
static pid_t pid = -1;

static int rd(uintptr_t a, void *p, size_t n) {
    CopyMemory q = {0};
    q.pid = pid; q.addr = a; q.buffer = p; q.size = n;
    errno = 0;
    int r = ioctl(fd, OP_READ_MEM, &q);
    if (r != (int)n) {
        fprintf(stderr, "READ_FAIL,0x%08" PRIxPTR ",%zu,%d,%d\n",
                a, n, r, errno);
        return 0;
    }
    return 1;
}
static int r32(uintptr_t a, uint32_t *v) { *v=0; return rd(a,v,4); }
static int valid(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u && !(p & 3u);
}
static pid_t find_pid(void) {
    FILE *f=popen("ps -A -o PID,NAME","r");
    if(!f) return -1;
    char line[512],name[256]; int n=0; pid_t found=-1;
    while(fgets(line,sizeof(line),f)) {
        name[0]=0;
        if(sscanf(line,"%d %255s",&n,name)!=2) continue;
        if(!strcmp(name,"com.dts.freefireth") ||
           !strncmp(name,"com.dts.freefireth:",19)) { found=(pid_t)n; break; }
    }
    pclose(f); return found;
}
static int module_base(uintptr_t *base) {
    ModuleBase q={0}; char name[]="libil2cpp.so";
    q.pid=pid; q.name=name;
    if(ioctl(fd,OP_MODULE_BASE,&q)!=0 || !q.base) return 0;
    *base=q.base; return 1;
}
static void raw_word(uint32_t native, uint32_t off, const char *label) {
    uint32_t v=0;
    if(r32((uintptr_t)native+off,&v))
        printf("%s,0x%08" PRIx32 "\n",label,v);
    else printf("%s,READ_FAILED\n",label);
}
int main(void) {
    uintptr_t base=0; uint64_t got_addr,cell_addr;
    uint32_t got=0,klass=0,statics=0,match=0,manager=0,managed=0,native=0;
    unsigned char raw[16]; float f[4];
    setvbuf(stdout,NULL,_IOLBF,0);
    pid=find_pid();
    if(pid<=0) { puts("TARGET_PROCESS_NOT_FOUND"); return 1; }
    fd=open(DEVICE,O_RDWR);
    if(fd<0) { perror("DEVICE_OPEN_FAILED"); return 1; }
    puts("TEST,TH_CAMERA_VIEWPORT_STATE_PROBE");
    puts("MODE,READ_ONLY");
    printf("PID,%d\n",pid);
    if(!module_base(&base)) { puts("MODULE_BASE_FAILED"); close(fd); return 1; }
    got_addr=(uint64_t)base+GF_GOT_RVA;
    cell_addr=(uint64_t)base+GF_TYPEINFO_RVA;
    if(got_addr>UINT32_MAX || cell_addr>UINT32_MAX ||
       !r32((uintptr_t)got_addr,&got) || got!=(uint32_t)cell_addr ||
       !r32(got,&klass) || !valid(klass) ||
       !r32((uintptr_t)klass+STATIC_FIELDS_OFF,&statics) || !valid(statics) ||
       !r32((uintptr_t)statics+CURRENT_MATCH_OFF,&match) || !valid(match) ||
       !r32((uintptr_t)match+CAMERA_MANAGER_OFF,&manager) || !valid(manager) ||
       !r32((uintptr_t)manager+MANAGER_CAMERA_OFF,&managed) || !valid(managed) ||
       !r32((uintptr_t)managed+CAMERA_NATIVE_OFF,&native) || !valid(native)) {
        puts("CAMERA_CHAIN_INVALID"); close(fd); return 1;
    }
    printf("NATIVE_CAMERA,0x%08" PRIx32 "\n",native);
    printf("VIEWPORT_RECT_ADDRESS,0x%08" PRIx32 "\n",native+VIEWPORT_RECT_OFF);
    if(rd((uintptr_t)native+VIEWPORT_RECT_OFF,raw,sizeof(raw))) {
        memcpy(f,raw,sizeof(f));
        printf("VIEWPORT_RECT_READ_STATUS,EXACT_16_BYTES\n");
        printf("VIEWPORT_RECT_FLOATS,%.9g,%.9g,%.9g,%.9g\n",
               (double)f[0],(double)f[1],(double)f[2],(double)f[3]);
        printf("VIEWPORT_RECT_FINITE_COUNT,%u\n",
               (unsigned)(isfinite(f[0])+isfinite(f[1])+isfinite(f[2])+isfinite(f[3])));
        printf("VIEWPORT_RECT_RAW_HEX,");
        for(unsigned i=0;i<16;i++) printf("%02X",raw[i]);
        putchar('\n');
    } else puts("VIEWPORT_RECT_READ_STATUS,FAILED");
    raw_word(native,0x32C,"NATIVE_CONTEXT_RAW_32C");
    raw_word(native,0x330,"NATIVE_CONTEXT_RAW_330");
    raw_word(native,0x378,"NATIVE_CONTEXT_RAW_378");
    raw_word(native,0x4C4,"NATIVE_MODE_RAW_4C4");
    uint8_t b=0;
    if(rd((uintptr_t)native+0x4D9,&b,1)) printf("NATIVE_FLAG_RAW_4D9,%u\n",b);
    else puts("NATIVE_FLAG_RAW_4D9,READ_FAILED");
    puts("TEST_STATUS,COMPLETE");
    puts("READ_ONLY_CONFIRMATION,NO_WRITES_NO_CALLS_NO_HOOKS");
    close(fd); return 0;
}
