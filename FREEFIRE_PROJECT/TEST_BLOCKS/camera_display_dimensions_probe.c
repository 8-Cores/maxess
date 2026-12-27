/*
 * camera_display_dimensions_probe.c
 * Read-only TH ARM32 read of the two Display object fields returned by
 * Unity's native pixelRect fallback virtual getters.
 *
 * Static disassembly identifies vtable +0x5c target as:
 *   ldr.w r0, [r0, #0xd0]; bx lr
 * and vtable +0x60 target as:
 *   ldr.w r0, [r0, #0xd4]; bx lr
 *
 * This probe reads DisplayObject+0xd0 and +0xd4 directly. It does not call
 * target code and performs no writes, hooks, or patches.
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
#define DISPLAY_WIDTH_FIELD 0xD0u
#define DISPLAY_HEIGHT_FIELD 0xD4u
#define SAMPLE_COUNT 5u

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
        fprintf(stderr, "READ_FAIL,0x%08" PRIxPTR ",%zu,%d,%d\n", a, n, r, errno);
        return 0;
    }
    return 1;
}
static int r32(uintptr_t a, uint32_t *v) { *v = 0; return rd(a, v, 4); }
static int valid_data(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u && !(p & 3u);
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
    pclose(f);
    return found;
}
static int module_base(uintptr_t *base) {
    ModuleBase q = {0};
    char name[] = "libunity.so";
    q.pid = pid; q.name = name;
    if (ioctl(fd, OP_MODULE_BASE, &q) != 0 || !q.base) return 0;
    *base = q.base;
    return 1;
}
int main(void) {
    uintptr_t base = 0;
    uint32_t singleton_slot, display = 0, width = 0, height = 0;
    setvbuf(stdout, NULL, _IOLBF, 0);
    puts("TEST,TH_CAMERA_DISPLAY_DIMENSIONS_PROBE");
    puts("MODE,READ_ONLY");
    pid = find_pid();
    if (pid <= 0) { puts("TARGET_PROCESS_NOT_FOUND"); return 1; }
    printf("PID,%d\n", pid);
    fd = open(DEVICE, O_RDWR);
    if (fd < 0) { perror("DEVICE_OPEN_FAILED"); return 1; }
    if (!module_base(&base) || base > UINT32_MAX) {
        puts("LIBUNITY_BASE_FAILED"); close(fd); return 1;
    }
    printf("LIBUNITY_BASE,0x%08" PRIxPTR "\n", base);
    singleton_slot = (uint32_t)base + DISPLAY_SINGLETON_RVA;
    printf("DISPLAY_SINGLETON_SLOT,0x%08" PRIx32 "\n", singleton_slot);
    if (!r32(singleton_slot, &display) || !valid_data(display)) {
        puts("DISPLAY_OBJECT_INVALID"); close(fd); return 1;
    }
    printf("DISPLAY_OBJECT,0x%08" PRIx32 "\n", display);
    printf("DISPLAY_WIDTH_FIELD_ADDRESS,0x%08" PRIx32 "\n", display + DISPLAY_WIDTH_FIELD);
    printf("DISPLAY_HEIGHT_FIELD_ADDRESS,0x%08" PRIx32 "\n", display + DISPLAY_HEIGHT_FIELD);

    for (unsigned i = 0; i < SAMPLE_COUNT; ++i) {
        if (!r32((uintptr_t)display + DISPLAY_WIDTH_FIELD, &width) ||
            !r32((uintptr_t)display + DISPLAY_HEIGHT_FIELD, &height)) {
            printf("SAMPLE_%u,READ_FAILED\n", i + 1);
            close(fd); return 1;
        }
        printf("SAMPLE,%u,WIDTH,%u,HEIGHT,%u,WIDTH_HEX,0x%08" PRIx32 ",HEIGHT_HEX,0x%08" PRIx32 "\n",
               i + 1, width, height, width, height);
        usleep(50000);
    }
    if (width == 0 || height == 0 || width > 16384 || height > 16384) {
        puts("DIMENSION_RANGE_STATUS,UNEXPECTED_VALUES");
    } else {
        puts("DIMENSION_RANGE_STATUS,PLAUSIBLE");
    }
    puts("TEST_STATUS,COMPLETE");
    puts("READ_ONLY_CONFIRMATION,NO_WRITES_NO_CALLS_NO_HOOKS");
    close(fd);
    return 0;
}
