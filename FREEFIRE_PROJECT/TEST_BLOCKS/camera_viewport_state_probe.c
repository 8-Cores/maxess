/*
 * camera_viewport_state_probe.c
 * Read-only TH ARM32 native Camera viewport state snapshot.
 *
 * Reads the normalized viewport rectangle candidate at NativeCamera+0x3B4,
 * plus a few raw context words used by the recovered pixelRect native path.
 * Raw context words are intentionally not assigned field semantics here.
 *
 * No writes, hooks, patches, or target-function invocations.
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

#define GAMEFACADE_GOT_RVA       0x0A150120u
#define GAMEFACADE_TYPEINFO_RVA  0x0A3E7334u
#define CLASS_STATIC_FIELDS      0x5Cu
#define CURRENT_MATCH_GAME       0x04u
#define MATCH_CAMERA_MANAGER     0x78u
#define MANAGER_GAME_CAMERA      0x10u
#define CAMERA_CACHED_NATIVE     0x08u

#define NATIVE_VIEWPORT_RECT     0x3B4u
#define NATIVE_RAW_CONTEXT_A     0x32Cu
#define NATIVE_RAW_CONTEXT_B     0x330u
#define NATIVE_RAW_CONTEXT_C     0x378u
#define NATIVE_RAW_MODE          0x4C4u
#define NATIVE_RAW_FLAG          0x4D9u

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

static int read_u32(uintptr_t address, uint32_t *value) {
    *value = 0;
    return read_mem(address, value, sizeof(*value));
}

static int read_u8(uintptr_t address, uint8_t *value) {
    *value = 0;
    return read_mem(address, value, sizeof(*value));
}

static int ptr_ok(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u && (p & 3u) == 0;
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

static int get_module_base(uintptr_t *base) {
    ModuleBase req;
    memset(&req, 0, sizeof(req));
    char module_name[] = "libil2cpp.so";
    req.pid = g_pid;
    req.name = module_name;

    errno = 0;
    int ret = ioctl(g_fd, OP_MODULE_BASE, &req);
    int saved_errno = errno;
    if (ret != 0 || req.base == 0) {
        fprintf(stderr, "MODULE_BASE_FAILED,ret=%d,errno=%d\n",
                ret, saved_errno);
        return 0;
    }
    *base = req.base;
    return 1;
}

static int resolve_native_camera(uint32_t *match_game,
                                 uint32_t *camera_manager,
                                 uint32_t *managed_camera,
                                 uint32_t *native_camera) {
    uintptr_t module_base = 0;
    uint64_t got_slot, expected_cell;
    uint32_t got_value = 0, facade_class = 0, static_fields = 0;

    if (!get_module_base(&module_base)) return 0;
    got_slot = (uint64_t)module_base + GAMEFACADE_GOT_RVA;
    expected_cell = (uint64_t)module_base + GAMEFACADE_TYPEINFO_RVA;
    if (got_slot > UINT32_MAX || expected_cell > UINT32_MAX) return 0;

    if (!read_u32((uintptr_t)got_slot, &got_value) ||
        got_value != (uint32_t)expected_cell ||
        !read_u32(got_value, &facade_class) || !ptr_ok(facade_class) ||
        !read_u32((uintptr_t)facade_class + CLASS_STATIC_FIELDS, &static_fields) ||
        !ptr_ok(static_fields) ||
        !read_u32((uintptr_t)static_fields + CURRENT_MATCH_GAME, match_game) ||
        !ptr_ok(*match_game) ||
        !read_u32((uintptr_t)*match_game + MATCH_CAMERA_MANAGER, camera_manager) ||
        !ptr_ok(*camera_manager) ||
        !read_u32((uintptr_t)*camera_manager + MANAGER_GAME_CAMERA, managed_camera) ||
        !ptr_ok(*managed_camera) ||
        !read_u32((uintptr_t)*managed_camera + CAMERA_CACHED_NATIVE, native_camera) ||
        !ptr_ok(*native_camera)) {
        fprintf(stderr, "CAMERA_CHAIN_INVALID\n");
        return 0;
    }

    printf("MODULE_BASE,0x%08" PRIxPTR "\n", module_base);
    printf("FACADE_CLASS,0x%08" PRIx32 "\n", facade_class);
    printf("STATIC_FIELDS,0x%08" PRIx32 "\n", static_fields);
    printf("MATCH_GAME,0x%08" PRIx32 "\n", *match_game);
    printf("CAMERA_MANAGER,0x%08" PRIx32 "\n", *camera_manager);
    printf("MANAGED_CAMERA,0x%08" PRIx32 "\n", *managed_camera);
    printf("NATIVE_CAMERA,0x%08" PRIx32 "\n", *native_camera);
    return 1;
}

static void print_rect(const unsigned char raw[16]) {
    float f[4];
    unsigned finite_count = 0;
    memcpy(f, raw, sizeof(f));
    for (unsigned i = 0; i < 4; ++i)
        if (isfinite(f[i])) finite_count++;

    printf("VIEWPORT_RECT_FLOATS,%.9g,%.9g,%.9g,%.9g\n",
           (double)f[0], (double)f[1], (double)f[2], (double)f[3]);
    printf("VIEWPORT_RECT_FINITE_COUNT,%u\n", finite_count);
    printf("VIEWPORT_RECT_RAW_HEX,");
    for (unsigned i = 0; i < 16; ++i) printf("%02X", raw[i]);
    printf("\n");
}

static void print_raw_word(const char *name, uint32_t offset,
                           uint32_t native_camera) {
    uint32_t value = 0;
    if (read_u32((uintptr_t)native_camera + offset, &value))
        printf("%s,0x%08" PRIx32 "\n", name, value);
    else
        printf("%s,READ_FAILED\n", name);
}

int main(void) {
    uint32_t match_game = 0, camera_manager = 0;
    uint32_t managed_camera = 0, native_camera = 0;
    unsigned char rect_raw[16];
    uint8_t raw_flag = 0;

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

    printf("TEST,TH_CAMERA_VIEWPORT_STATE_PROBE\n");
    printf("MODE,READ_ONLY\n");
    printf("TARGET_PACKAGE,com.dts.freefireth\n");
    printf("TARGET_ABI,ARM32_ELF32\n");
    printf("PID,%d\n", g_pid);
    printf("VIEWPORT_RECT_OFFSET,0x%X\n", NATIVE_VIEWPORT_RECT);
    printf("NOTE,VIEWPORT_RECT_IS_A_STATICALLY_RECOVERED_NORMALIZED_RECT_CANDIDATE\n");
    printf("NOTE,OTHER_CONTEXT_VALUES_ARE_RAW_WORDS_WITHOUT_FIELD_SEMANTICS\n");

    if (!resolve_native_camera(&match_game, &camera_manager,
                               &managed_camera, &native_camera)) {
        close(g_fd);
        return 1;
    }

    printf("VIEWPORT_RECT_ADDRESS,0x%08" PRIx32 "\n",
           native_camera + NATIVE_VIEWPORT_RECT);
    if (read_mem((uintptr_t)native_camera + NATIVE_VIEWPORT_RECT,
                 rect_raw, sizeof(rect_raw))) {
        printf("VIEWPORT_RECT_READ_STATUS,EXACT_16_BYTES\n");
        print_rect(rect_raw);
    } else {
        printf("VIEWPORT_RECT_READ_STATUS,FAILED\n");
    }

    print_raw_word("NATIVE_CONTEXT_RAW_32C", NATIVE_RAW_CONTEXT_A, native_camera);
    print_raw_word("NATIVE_CONTEXT_RAW_330", NATIVE_RAW_CONTEXT_B, native_camera);
    print_raw_word("NATIVE_CONTEXT_RAW_378", NATIVE_RAW_CONTEXT_C, native_camera);
    print_raw_word("NATIVE_MODE_RAW_4C4", NATIVE_RAW_MODE, native_camera);

    if (read_u8((uintptr_t)native_camera + NATIVE_RAW_FLAG, &raw_flag))
        printf("NATIVE_FLAG_RAW_4D9,%u\n", raw_flag);
    else
        printf("NATIVE_FLAG_RAW_4D9,READ_FAILED\n");

    printf("TEST_STATUS,COMPLETE\n");
    printf("READ_ONLY_CONFIRMATION,NO_WRITES_NO_CALLS_NO_HOOKS\n");
    close(g_fd);
    return 0;
}
