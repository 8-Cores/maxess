/*
 * character_controller_icall_cache_probe.c
 * Read-only inspection of Unity CharacterController internal-call caches.
 *
 * The four cache-slot RVAs were recovered from the ARM32 lazy-resolution
 * trampolines in libil2cpp.so. This probe reads the cached function pointers;
 * it does not invoke Unity methods or modify process memory.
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

#define ICALL_RADIUS_SLOT_RVA 0x0A5C16B8u
#define ICALL_HEIGHT_SLOT_RVA 0x0A5C16C0u
#define ICALL_CENTER_SLOT_RVA 0x0A5C1704u
#define ICALL_UP_SLOT_RVA 0x0A5C170Cu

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

static int fd = -1;
static pid_t target_pid = -1;

static int read_mem(uintptr_t address, void *out, size_t size) {
    CopyMemory request;
    memset(&request, 0, sizeof(request));
    request.pid = target_pid;
    request.addr = address;
    request.buffer = out;
    request.size = size;
    errno = 0;
    int result = ioctl(fd, OP_READ_MEM, &request);
    if (result != (int)size) {
        fprintf(stderr, "READ_FAIL,0x%08" PRIxPTR ",%zu,%d,%d\n",
                address, size, result, errno);
        return 0;
    }
    return 1;
}

static int read_u32(uintptr_t address, uint32_t *value) {
    *value = 0;
    return read_mem(address, value, sizeof(*value));
}

static pid_t find_pid(void) {
    FILE *stream = popen("ps -A -o PID,NAME", "r");
    if (!stream) return -1;
    char line[512], name[256];
    int pid = 0;
    pid_t found = -1;
    while (fgets(line, sizeof(line), stream)) {
        if (sscanf(line, "%d %255s", &pid, name) != 2) continue;
        if (!strcmp(name, "com.dts.freefireth") ||
            !strncmp(name, "com.dts.freefireth:", 19)) {
            found = (pid_t)pid;
            break;
        }
    }
    pclose(stream);
    return found;
}

static int get_module_base(const char *name, uintptr_t *base) {
    ModuleBase request;
    memset(&request, 0, sizeof(request));
    request.pid = target_pid;
    request.name = (char *)name;
    errno = 0;
    int result = ioctl(fd, OP_MODULE_BASE, &request);
    if (result != 0 || !request.base) {
        fprintf(stderr, "MODULE_BASE_FAIL,%s,%d,%d\n",
                name, result, errno);
        return 0;
    }
    *base = request.base;
    printf("MODULE_BASE_%s,0x%08" PRIxPTR "\n", name, *base);
    return 1;
}

static void print_mapping(uintptr_t address) {
    char path[64], line[1024], perms[8], name[512];
    snprintf(path, sizeof(path), "/proc/%d/maps", target_pid);
    FILE *stream = fopen(path, "r");
    if (!stream) {
        printf("TARGET_MAP,UNAVAILABLE\n");
        return;
    }
    while (fgets(line, sizeof(line), stream)) {
        unsigned long start = 0, end = 0;
        name[0] = 0;
        if (sscanf(line, "%lx-%lx %7s %*s %*s %*s %511[^\n]",
                   &start, &end, perms, name) < 3) continue;
        if (address >= (uintptr_t)start && address < (uintptr_t)end) {
            printf("TARGET_MAP,%s,%s\n", perms,
                   name[0] ? name : "[anonymous]");
            fclose(stream);
            return;
        }
    }
    fclose(stream);
    printf("TARGET_MAP,NOT_MAPPED\n");
}

static void inspect_icall(const char *name, uintptr_t il2cpp_base,
                          uintptr_t unity_base, uint32_t slot_rva) {
    uint64_t slot64 = (uint64_t)il2cpp_base + slot_rva;
    uint32_t target = 0;
    printf("\nICALL,%s\nCACHE_SLOT_RVA,0x%08" PRIx32 "\n",
           name, slot_rva);
    if (slot64 > UINT32_MAX) {
        printf("CACHE_SLOT_STATUS,ADDRESS_OVERFLOW\n");
        return;
    }
    printf("CACHE_SLOT_RUNTIME,0x%08" PRIx64 "\n", slot64);
    if (!read_u32((uintptr_t)slot64, &target)) {
        printf("CACHE_SLOT_STATUS,READ_FAILED\n");
        return;
    }
    printf("CACHE_SLOT_STATUS,READ_OK\n");
    printf("RESOLVED_FUNCTION_POINTER,0x%08" PRIx32 "\n", target);
    if (!target) {
        printf("ICALL_STATE,NOT_RESOLVED_OR_NOT_CACHED\n");
        return;
    }
    if ((uintptr_t)target >= unity_base)
        printf("DELTA_FROM_LIBUNITY_BASE,0x%08" PRIxPTR "\n",
               (uintptr_t)target - unity_base);
    else
        printf("DELTA_FROM_LIBUNITY_BASE,BELOW_BASE_OR_OTHER_MODULE\n");
    print_mapping((uintptr_t)target);
}

int main(void) {
    printf("TEST,CHARACTER_CONTROLLER_ICALL_CACHE_PROBE\n");
    printf("MODE,READ_ONLY_POINTER_INSPECTION\n");
    printf("TARGET_PACKAGE,com.dts.freefireth\n");
    target_pid = find_pid();
    if (target_pid <= 0) {
        fprintf(stderr, "TARGET_NOT_FOUND\n");
        return 1;
    }
    printf("PID,%d\n", target_pid);
    fd = open(DEVICE, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "DRIVER_OPEN_FAIL,%d,%s\n", errno, strerror(errno));
        return 1;
    }

    uintptr_t il2cpp = 0, unity = 0;
    if (!get_module_base("libil2cpp.so", &il2cpp) ||
        !get_module_base("libunity.so", &unity)) {
        close(fd);
        return 1;
    }

    printf("CACHE_SLOT_SOURCE,ARM32_LAZY_ICALL_TRAMPOLINE_DISASSEMBLY\n");
    inspect_icall("CharacterController_get_radius", il2cpp, unity,
                  ICALL_RADIUS_SLOT_RVA);
    inspect_icall("CharacterController_get_height", il2cpp, unity,
                  ICALL_HEIGHT_SLOT_RVA);
    inspect_icall("CharacterController_get_center_Injected", il2cpp, unity,
                  ICALL_CENTER_SLOT_RVA);
    inspect_icall("CharacterController_get_upDirection_Injected", il2cpp,
                  unity, ICALL_UP_SLOT_RVA);

    printf("\nNO_ENGINE_CALLS,YES\nNO_WRITES_HOOKS_PATCHES,YES\n");
    printf("TEST_STATUS,READ_ONLY_COMPLETE\n");
    close(fd);
    return 0;
}
