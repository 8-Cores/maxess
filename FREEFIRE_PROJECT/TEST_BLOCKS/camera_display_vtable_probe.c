/*
 * camera_display_vtable_probe.c
 * Read-only TH ARM32 inspection of the Display singleton used by Unity's
 * native Camera.pixelRect fallback. Reads the singleton, vtable slots +0x5c
 * and +0x60, and short code windows for both virtual targets.
 * No target calls, writes, hooks, or patches.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define DEVICE "/dev/phmeop"
#define OP_READ_MEM 0x801
#define OP_MODULE_BASE 0x803
#define DISPLAY_SINGLETON_RVA 0x00F258D4u
#define VTABLE_WIDTH_SLOT 0x5Cu
#define VTABLE_HEIGHT_SLOT 0x60u
#define CODE_WINDOW_SIZE 32u
#define MAX_IMAGE_SPAN 0x01000000u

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
        fprintf(stderr, "READ_FAIL,0x%08" PRIxPTR ",%zu,%d,%d\\n", a, n, r, errno);
        return 0;
    }
    return 1;
}
static int r32(uintptr_t a, uint32_t *v) { *v = 0; return rd(a, v, 4); }
static int valid_data(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u && !(p & 3u);
}
static int valid_code(uint32_t p, uintptr_t base) {
    uint32_t a = p & ~1u;
    return a >= base + 0x1000u && (uint64_t)a < (uint64_t)base + MAX_IMAGE_SPAN;
}
static pid_t find_pid(void) {
    FILE *f = popen("ps -A -o PID,NAME", "r");
    if (!f) return -1;
    char line[512], name[256]; int n = 0; pid_t found = -1;
    while (fgets(line, sizeof(line), f)) {
        name[0] = 0;
        if (sscanf(line, "%d %255s", &n, name) != 2) continue;
        if (!strcmp(name, "com.dts.freefireth") || !strncmp(name, "com.dts.freefireth:", 19)) {
            found = (pid_t)n; break;
        }
    }
    pclose(f); return found;
}
static int module_base(uintptr_t *base) {
    ModuleBase q = {0}; char name[] = "libunity.so";
    q.pid = pid; q.name = name;
    if (ioctl(fd, OP_MODULE_BASE, &q) != 0 || !q.base) return 0;
    *base = q.base; return 1;
}
static void dump_code(const char *label, uint32_t fn, uintptr_t base) {
    uint8_t b[CODE_WINDOW_SIZE];
    uint32_t a = fn & ~1u;
    printf("%s_POINTER,0x%08" PRIx32 "\\n", label, fn);
    printf("%s_STATE,%s\\n", label, (fn & 1u) ? "THUMB" : "ARM");
    if (!valid_code(fn, base)) { printf("%s_CODE_STATUS,OUTSIDE_LIBUNITY_RANGE\\n", label); return; }
    printf("%s_RVA,0x%08" PRIx32 "\\n", label, a - (uint32_t)base);
    if (!rd((uintptr_t)a, b, sizeof(b))) { printf("%s_CODE_STATUS,READ_FAILED\\n", label); return; }
    printf("%s_CODE_HEX,", label);
    for (unsigned i = 0; i < sizeof(b); ++i) printf("%02X", b[i]);
    putchar('\\n');
    printf("%s_CODE_STATUS,EXACT_%u_BYTES\\n", label, CODE_WINDOW_SIZE);
}
int main(void) {
    uintptr_t base = 0;
    uint32_t singleton_addr, object = 0, vtable = 0, width_fn = 0, height_fn = 0;
    setvbuf(stdout, NULL, _IOLBF, 0);
    puts("TEST,TH_CAMERA_DISPLAY_VTABLE_PROBE");
    puts("MODE,READ_ONLY");
    pid = find_pid();
    if (pid <= 0) { puts("TARGET_PROCESS_NOT_FOUND"); return 1; }
    printf("PID,%d\\n", pid);
    fd = open(DEVICE, O_RDWR);
    if (fd < 0) { perror("DEVICE_OPEN_FAILED"); return 1; }
    if (!module_base(&base) || base > UINT32_MAX) { puts("LIBUNITY_BASE_FAILED"); close(fd); return 1; }
    printf("LIBUNITY_BASE,0x%08" PRIxPTR "\\n", base);
    singleton_addr = (uint32_t)base + DISPLAY_SINGLETON_RVA;
    printf("DISPLAY_SINGLETON_SLOT,0x%08" PRIx32 "\\n", singleton_addr);
    if (!r32(singleton_addr, &object) || !valid_data(object)) {
        puts("DISPLAY_SINGLETON_OBJECT_INVALID"); close(fd); return 1;
    }
    printf("DISPLAY_OBJECT,0x%08" PRIx32 "\\n", object);
    if (!r32(object, &vtable) || !valid_data(vtable)) {
        puts("DISPLAY_VTABLE_INVALID"); close(fd); return 1;
    }
    printf("DISPLAY_VTABLE,0x%08" PRIx32 "\\n", vtable);
    if (!r32((uintptr_t)vtable + VTABLE_WIDTH_SLOT, &width_fn)) {
        puts("DISPLAY_WIDTH_SLOT_READ_FAILED"); close(fd); return 1;
    }
    if (!r32((uintptr_t)vtable + VTABLE_HEIGHT_SLOT, &height_fn)) {
        puts("DISPLAY_HEIGHT_SLOT_READ_FAILED"); close(fd); return 1;
    }
    dump_code("DISPLAY_WIDTH_METHOD", width_fn, base);
    dump_code("DISPLAY_HEIGHT_METHOD", height_fn, base);
    puts("TEST_STATUS,COMPLETE");
    puts("READ_ONLY_CONFIRMATION,NO_WRITES_NO_CALLS_NO_HOOKS");
    close(fd);
    return 0;
}
