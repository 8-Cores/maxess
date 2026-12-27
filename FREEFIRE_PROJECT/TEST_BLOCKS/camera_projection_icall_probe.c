/* Read-only probe of the two Unity Camera projection ICall cache slots.
 * Captures target code only when a pointer is already cached in libunity.so.
 * Never invokes the target methods and performs no writes/hooks/patches.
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
#define W2S_SLOT_RVA 0x0A5BEEC4u
#define W2V_SLOT_RVA 0x0A5BEF40u
#define UNITY_TEXT_START 0x001B3010u
#define UNITY_TEXT_END 0x00EB1B18u
#define CODE_SIZE 64u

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
static pid_t find_pid(void) {
    FILE *f = popen("ps -A -o PID,NAME", "r");
    if (!f) return -1;
    char line[512], name[256]; int n = 0; pid_t found = -1;
    while (fgets(line, sizeof(line), f)) {
        name[0] = 0;
        if (sscanf(line, "%d %255s", &n, name) != 2) continue;
        if (!strcmp(name, "com.dts.freefireth") ||
            !strncmp(name, "com.dts.freefireth:", 19)) { found = (pid_t)n; break; }
    }
    pclose(f);
    return found;
}
static int module_base(const char *module, uintptr_t *base) {
    ModuleBase q = {0}; char name[64];
    size_t n = strlen(module);
    if (!n || n >= sizeof(name)) return 0;
    memcpy(name, module, n + 1);
    q.pid = pid; q.name = name;
    if (ioctl(fd, OP_MODULE_BASE, &q) != 0 || !q.base) return 0;
    *base = q.base;
    printf("%s_BASE,0x%08" PRIxPTR "\n", module, *base);
    return 1;
}
static void inspect(const char *label, uint32_t rva,
                    uintptr_t il2cpp, uintptr_t unity) {
    uint64_t slot = (uint64_t)il2cpp + rva;
    uint32_t fn = 0;
    printf("\nCACHE,%s\nCACHE_SLOT_RVA,0x%08" PRIx32 "\n", label, rva);
    if (slot > UINT32_MAX) { puts("CACHE_SLOT_STATUS,OVERFLOW"); return; }
    printf("CACHE_SLOT_ADDRESS,0x%08" PRIx64 "\n", slot);
    if (!rd((uintptr_t)slot, &fn, 4)) { puts("CACHE_READ_STATUS,FAILED"); return; }
    puts("CACHE_READ_STATUS,EXACT");
    printf("CACHED_FUNCTION_POINTER,0x%08" PRIx32 "\n", fn);
    if (!fn) { puts("CACHE_STATE,UNRESOLVED_OR_NOT_YET_INVOKED"); return; }
    uint32_t code = fn & ~1u;
    printf("FUNCTION_MODE,%s\n", (fn & 1u) ? "THUMB" : "ARM");
    uint64_t lo = (uint64_t)unity + UNITY_TEXT_START;
    uint64_t hi = (uint64_t)unity + UNITY_TEXT_END;
    if ((uint64_t)code < lo || (uint64_t)code >= hi) {
        puts("FUNCTION_LOCATION,OUTSIDE_LIBUNITY_TEXT"); return;
    }
    puts("FUNCTION_LOCATION,LIBUNITY_TEXT");
    printf("FUNCTION_RVA,0x%08" PRIx64 "\n", (uint64_t)code - unity);
    unsigned char bytes[CODE_SIZE];
    if (!rd(code, bytes, sizeof(bytes))) { puts("CODE_WINDOW_STATUS,FAILED"); return; }
    puts("CODE_WINDOW_STATUS,EXACT_64_BYTES");
    puts("CODE_WINDOW_HEX");
    for (unsigned i = 0; i < sizeof(bytes); ++i) {
        printf("%02X%s", bytes[i], (i % 16u == 15u) ? "\n" : " ");
    }
}
int main(void) {
    uintptr_t il2cpp = 0, unity = 0;
    setvbuf(stdout, NULL, _IOLBF, 0);
    pid = find_pid();
    if (pid <= 0) { puts("TARGET_PROCESS_NOT_FOUND,com.dts.freefireth"); return 1; }
    fd = open(DEVICE, O_RDWR);
    if (fd < 0) { perror("DEVICE_OPEN_FAILED"); return 1; }
    puts("TEST,TH_CAMERA_PROJECTION_ICALL_PROBE");
    puts("MODE,READ_ONLY");
    puts("TARGET_PACKAGE,com.dts.freefireth");
    puts("TARGET_ABI,ARM32_ELF32");
    printf("PID,%d\n", pid);
    puts("NOTE,CACHE_SLOTS_ARE_READ_ONLY_GLOBAL_POINTERS");
    puts("NOTE,ZERO_MEANS_THIS_WRAPPER_HAS_NOT_CACHED_A_TARGET");
    puts("NOTE,NO_TARGET_FUNCTION_IS_INVOKED");
    if (!module_base("libil2cpp.so", &il2cpp) ||
        !module_base("libunity.so", &unity)) { close(fd); return 1; }
    inspect("WORLD_TO_SCREEN_POINT_INJECTED", W2S_SLOT_RVA, il2cpp, unity);
    inspect("WORLD_TO_VIEWPORT_POINT_INJECTED", W2V_SLOT_RVA, il2cpp, unity);
    puts("TEST_STATUS,COMPLETE");
    puts("READ_ONLY_CONFIRMATION,NO_WRITES_NO_CALLS_NO_HOOKS");
    close(fd);
    return 0;
}
