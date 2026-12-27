/*
 * camera_icall_cache_probe.c
 * Read-only inspection of Unity Camera internal-call cache slots.
 *
 * Purpose:
 *   Check whether the managed IL2CPP wrappers for Camera.pixelRect,
 *   Camera.pixelWidth, and Camera.pixelHeight have already resolved their
 *   Unity native function pointers. If a pointer is cached and lies in
 *   libunity.so .text, dump a small code window for static disassembly.
 *
 * This probe does not call any target function, write process memory,
 * change cache slots, install hooks, or patch code.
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

/* Derived from ARM32 PC-relative cache-slot references in libil2cpp.so. */
#define CAMERA_PIXELWIDTH_ICALL_SLOT_RVA  0x0A5BEE44u
#define CAMERA_PIXELHEIGHT_ICALL_SLOT_RVA 0x0A5BEE48u
#define CAMERA_PIXELRECT_ICALL_SLOT_RVA   0x0A5BEEACu

#define LIBUNITY_TEXT_START_RVA 0x001B3010u
#define LIBUNITY_TEXT_END_RVA   0x00EB1B18u
#define CODE_WINDOW_BYTES       64u

typedef struct {
    pid_t pid;
    uintptr_t addr;
    void *buffer;
    size_t size;
} CopyMemory;

typedef struct {
    pid_t pid;
    char *name;
    uintptr_t base;
} ModuleBase;

static int g_fd = -1;
static pid_t g_pid = -1;

static int read_mem(uintptr_t address, void *buffer, size_t size) {
    CopyMemory req;
    memset(&req, 0, sizeof(req));
    req.pid = g_pid;
    req.addr = address;
    req.buffer = buffer;
    req.size = size;

    errno = 0;
    int ret = ioctl(g_fd, OP_READ_MEM, &req);
    int saved_errno = errno;
    if (ret != (int)size) {
        fprintf(stderr,
            "READ_FAIL,address=0x%08" PRIxPTR
            ",requested=%zu,ret=%d,errno=%d,%s\n",
            address, size, ret, saved_errno, strerror(saved_errno));
        return 0;
    }
    return 1;
}

static pid_t find_target_pid(void) {
    FILE *fp = popen("ps -A -o PID,NAME", "r");
    if (!fp) return -1;

    char line[512], name[256];
    int pid = 0;
    pid_t found = -1;

    while (fgets(line, sizeof(line), fp)) {
        name[0] = '\0';
        if (sscanf(line, "%d %255s", &pid, name) != 2) continue;
        if (!strcmp(name, "com.dts.freefireth") ||
            !strncmp(name, "com.dts.freefireth:", 19)) {
            found = (pid_t)pid;
            break;
        }
    }

    pclose(fp);
    return found;
}

static int get_module_base(const char *module_name, uintptr_t *base) {
    ModuleBase req;
    memset(&req, 0, sizeof(req));

    char name[64];
    size_t n = strlen(module_name);
    if (n == 0 || n >= sizeof(name)) return 0;
    memcpy(name, module_name, n + 1);

    req.pid = g_pid;
    req.name = name;

    errno = 0;
    int ret = ioctl(g_fd, OP_MODULE_BASE, &req);
    int saved_errno = errno;
    if (ret != 0 || req.base == 0) {
        fprintf(stderr,
            "MODULE_BASE_FAILED,module=%s,ret=%d,errno=%d\n",
            module_name, ret, saved_errno);
        return 0;
    }

    *base = req.base;
    printf("%s_BASE,0x%08" PRIxPTR "\n", module_name, *base);
    return 1;
}

static void print_hex(const unsigned char *bytes, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (i && (i % 16u) == 0u) printf("\n");
        printf("%02X", bytes[i]);
        if ((i % 16u) != 15u && i + 1u < length) printf(" ");
    }
    printf("\n");
}

static void inspect_cache(const char *label,
                          uint32_t slot_rva,
                          uintptr_t il2cpp_base,
                          uintptr_t unity_base) {
    uint64_t slot64 = (uint64_t)il2cpp_base + slot_rva;
    uint32_t function_pointer = 0;

    printf("\nCACHE,%s\n", label);
    printf("CACHE_SLOT_RVA,0x%08" PRIx32 "\n", slot_rva);

    if (slot64 > UINT32_MAX) {
        printf("CACHE_SLOT_ADDRESS_STATUS,ADDRESS_OVERFLOW\n");
        return;
    }

    printf("CACHE_SLOT_ADDRESS,0x%08" PRIx64 "\n", slot64);
    if (!read_mem((uintptr_t)slot64, &function_pointer,
                  sizeof(function_pointer))) {
        printf("CACHE_READ_STATUS,FAILED\n");
        return;
    }

    printf("CACHE_READ_STATUS,EXACT\n");
    printf("CACHED_FUNCTION_POINTER,0x%08" PRIx32 "\n",
           function_pointer);

    if (function_pointer == 0) {
        printf("CACHE_STATE,UNRESOLVED_OR_NOT_YET_INVOKED\n");
        return;
    }

    uint32_t code_address = function_pointer & ~1u;
    printf("FUNCTION_MODE,%s\n",
           (function_pointer & 1u) ? "THUMB" : "ARM");

    uint64_t unity_text_start = (uint64_t)unity_base + LIBUNITY_TEXT_START_RVA;
    uint64_t unity_text_end = (uint64_t)unity_base + LIBUNITY_TEXT_END_RVA;

    if ((uint64_t)code_address < unity_text_start ||
        (uint64_t)code_address >= unity_text_end) {
        printf("FUNCTION_LOCATION,OUTSIDE_LIBUNITY_TEXT\n");
        printf("FUNCTION_ADDRESS_ALIGNED,0x%08" PRIx32 "\n", code_address);
        return;
    }

    printf("FUNCTION_LOCATION,LIBUNITY_TEXT\n");
    printf("FUNCTION_RVA,0x%08" PRIx64 "\n",
           (uint64_t)code_address - (uint64_t)unity_base);

    unsigned char code[CODE_WINDOW_BYTES];
    if (!read_mem((uintptr_t)code_address, code, sizeof(code))) {
        printf("CODE_WINDOW_STATUS,FAILED\n");
        return;
    }

    printf("CODE_WINDOW_STATUS,EXACT_64_BYTES\n");
    printf("CODE_WINDOW_HEX\n");
    print_hex(code, sizeof(code));
}

int main(void) {
    uintptr_t il2cpp_base = 0, unity_base = 0;

    setvbuf(stdout, NULL, _IOLBF, 0);
    g_pid = find_target_pid();
    if (g_pid <= 0) {
        fprintf(stderr, "TARGET_PROCESS_NOT_FOUND,com.dts.freefireth\n");
        return 1;
    }

    g_fd = open(DEVICE, O_RDWR);
    if (g_fd < 0) {
        fprintf(stderr, "DEVICE_OPEN_FAILED,%s,%s\n",
                DEVICE, strerror(errno));
        return 1;
    }

    printf("TEST,TH_CAMERA_ICALL_CACHE_PROBE\n");
    printf("MODE,READ_ONLY\n");
    printf("TARGET_PACKAGE,com.dts.freefireth\n");
    printf("TARGET_ABI,ARM32_ELF32\n");
    printf("PID,%d\n", g_pid);
    printf("NOTE,CACHE_SLOTS_ARE_READ_ONLY_GLOBAL_POINTERS\n");
    printf("NOTE,NO_TARGET_FUNCTION_IS_INVOKED\n");
    printf("NOTE,ZERO_CACHE_POINTER_MEANS_NOT_RESOLVED_BY_THIS_WRAPPER_YET\n");

    if (!get_module_base("libil2cpp.so", &il2cpp_base) ||
        !get_module_base("libunity.so", &unity_base)) {
        close(g_fd);
        return 1;
    }

    inspect_cache("CAMERA_PIXELRECT_INJECTED",
                  CAMERA_PIXELRECT_ICALL_SLOT_RVA,
                  il2cpp_base, unity_base);
    inspect_cache("CAMERA_PIXELWIDTH",
                  CAMERA_PIXELWIDTH_ICALL_SLOT_RVA,
                  il2cpp_base, unity_base);
    inspect_cache("CAMERA_PIXELHEIGHT",
                  CAMERA_PIXELHEIGHT_ICALL_SLOT_RVA,
                  il2cpp_base, unity_base);

    printf("\nTEST_STATUS,COMPLETE\n");
    printf("READ_ONLY_CONFIRMATION,NO_WRITES_NO_CALLS_NO_HOOKS\n");

    close(g_fd);
    return 0;
}
