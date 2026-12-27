/*
 * camera_matrix_snapshot_probe.c
 * Read-only TH ARM32 native Camera matrix snapshot.
 *
 * Usage:
 *   su -c "$HOME/camera_matrix_snapshot_probe"
 *
 * Captures eight 4x4 matrix snapshots at 250 ms intervals. Rotate the in-game
 * camera gently during the capture to make the View matrix's response visible.
 * No memory writes, method invocation, hooks, or patching are performed.
 *
 * Static source path:
 *   MatchGame+0x78 -> CameraControllerManager
 *   manager+0x10 -> managed UnityEngine.Camera (normal getter fallback)
 *   Camera+0x08 -> native Unity Camera (Object.GetCachedPtr)
 *
 * Native matrix slots identified in libunity.so:
 *   +0x60 with update flag +0x49E (View matrix path)
 *   +0xA0 with update flag +0x49C (Projection matrix path)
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
#include <time.h>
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

#define VIEW_MATRIX_OFFSET       0x60u
#define PROJECTION_MATRIX_OFFSET 0xA0u
#define VIEW_DIRTY_OFFSET        0x49Eu
#define PROJECTION_DIRTY_OFFSET  0x49Cu
#define MATRIX_BYTES             0x40u
#define SAMPLE_COUNT             8u
#define SAMPLE_INTERVAL_US       250000u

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

static int ptr_ok(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u && (p & 3u) == 0;
}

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
        fprintf(stderr, "MODULE_BASE_FAILED,ret=%d,errno=%d\n", ret, saved_errno);
        return 0;
    }
    *base = req.base;
    return 1;
}

static int resolve_camera_manager(uint32_t *match_game,
                                  uint32_t *camera_manager) {
    uintptr_t module_base = 0;
    uint64_t got_slot, expected_cell;
    uint32_t got_value = 0, facade_class = 0, static_fields = 0;

    if (!get_module_base(&module_base)) return 0;
    got_slot = (uint64_t)module_base + GAMEFACADE_GOT_RVA;
    expected_cell = (uint64_t)module_base + GAMEFACADE_TYPEINFO_RVA;
    if (got_slot > UINT32_MAX || expected_cell > UINT32_MAX) return 0;

    if (!read_u32((uintptr_t)got_slot, &got_value) ||
        got_value != (uint32_t)expected_cell) {
        fprintf(stderr, "GAMEFACADE_TYPEINFO_CELL_MISMATCH_OR_READ_FAILURE\n");
        return 0;
    }
    if (!read_u32(got_value, &facade_class) || !ptr_ok(facade_class) ||
        !read_u32((uintptr_t)facade_class + CLASS_STATIC_FIELDS, &static_fields) ||
        !ptr_ok(static_fields) ||
        !read_u32((uintptr_t)static_fields + CURRENT_MATCH_GAME, match_game) ||
        !ptr_ok(*match_game) ||
        !read_u32((uintptr_t)*match_game + MATCH_CAMERA_MANAGER, camera_manager) ||
        !ptr_ok(*camera_manager)) {
        fprintf(stderr, "MATCHGAME_OR_CAMERA_MANAGER_CHAIN_INVALID\n");
        return 0;
    }

    printf("MODULE_BASE,0x%08" PRIxPTR "\n", module_base);
    printf("GAMEFACADE_CLASS,0x%08" PRIx32 "\n", facade_class);
    printf("STATIC_FIELDS,0x%08" PRIx32 "\n", static_fields);
    printf("MATCH_GAME,0x%08" PRIx32 "\n", *match_game);
    printf("CAMERA_CONTROLLER_MANAGER,0x%08" PRIx32 "\n", *camera_manager);
    return 1;
}

static int resolve_native_camera(uint32_t manager,
                                 uint32_t *managed_camera,
                                 uint32_t *native_camera) {
    if (!read_u32((uintptr_t)manager + MANAGER_GAME_CAMERA, managed_camera) ||
        !ptr_ok(*managed_camera)) {
        fprintf(stderr, "MANAGED_GAME_CAMERA_INVALID\n");
        return 0;
    }
    if (!read_u32((uintptr_t)*managed_camera + CAMERA_CACHED_NATIVE, native_camera) ||
        !ptr_ok(*native_camera)) {
        fprintf(stderr, "NATIVE_CAMERA_POINTER_INVALID\n");
        return 0;
    }
    return 1;
}

static void print_matrix(const char *label, const unsigned char raw[MATRIX_BYTES]) {
    float v[16];
    unsigned finite_count = 0;
    memcpy(v, raw, sizeof(v));

    printf("%s_FLOATS", label);
    for (unsigned i = 0; i < 16; ++i) {
        if (isfinite(v[i])) finite_count++;
        printf(",% .7g", (double)v[i]);
    }
    printf("\n%s_FINITE_COUNT,%u\n", label, finite_count);

    printf("%s_RAW_HEX,", label);
    for (unsigned i = 0; i < MATRIX_BYTES; ++i)
        printf("%02X", raw[i]);
    printf("\n");

    /* Unity Matrix4x4 data order: m00,m10,m20,m30,m01,...,m33. */
    printf("%s_ROWS\n", label);
    for (unsigned row = 0; row < 4; ++row) {
        printf("ROW%u,% .7g,% .7g,% .7g,% .7g\n",
            row,
            (double)v[row],
            (double)v[4u + row],
            (double)v[8u + row],
            (double)v[12u + row]);
    }
}

static uint64_t elapsed_ms(const struct timespec *start) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t sec = (int64_t)now.tv_sec - (int64_t)start->tv_sec;
    int64_t nsec = (int64_t)now.tv_nsec - (int64_t)start->tv_nsec;
    return (uint64_t)(sec * 1000 + nsec / 1000000);
}

int main(void) {
    uint32_t match_game = 0, camera_manager = 0;
    unsigned char previous_view[MATRIX_BYTES] = {0};
    unsigned char previous_projection[MATRIX_BYTES] = {0};
    int have_previous = 0;

    setvbuf(stdout, NULL, _IOLBF, 0);
    g_pid = find_target_pid();
    if (g_pid <= 0) {
        fprintf(stderr, "TARGET_PROCESS_NOT_FOUND,com.dts.freefireth\n");
        return 1;
    }

    g_fd = open(DEVICE, O_RDWR);
    if (g_fd < 0) {
        fprintf(stderr, "DEVICE_OPEN_FAILED,%s,%s\n", DEVICE, strerror(errno));
        return 1;
    }

    printf("TEST,TH_CAMERA_MATRIX_SNAPSHOT_PROBE\n");
    printf("MODE,READ_ONLY\n");
    printf("TARGET_PACKAGE,com.dts.freefireth\n");
    printf("TARGET_ABI,ARM32_ELF32\n");
    printf("PID,%d\n", g_pid);
    printf("SAMPLE_COUNT,%u\n", SAMPLE_COUNT);
    printf("SAMPLE_INTERVAL_MS,250\n");
    printf("VIEW_SLOT_OFFSET,0x%X\n", VIEW_MATRIX_OFFSET);
    printf("VIEW_DIRTY_FLAG_OFFSET,0x%X\n", VIEW_DIRTY_OFFSET);
    printf("PROJECTION_SLOT_OFFSET,0x%X\n", PROJECTION_MATRIX_OFFSET);
    printf("PROJECTION_DIRTY_FLAG_OFFSET,0x%X\n", PROJECTION_DIRTY_OFFSET);
    printf("NOTE,ROTATE_CAMERA_GENTLY_DURING_CAPTURE_TO_COMPARE_VIEW_CHANGES\n");
    printf("NOTE,DIRTY_FLAGS_ARE_REPORTED_NOT_MODIFIED\n");

    if (!resolve_camera_manager(&match_game, &camera_manager)) {
        close(g_fd);
        return 1;
    }

    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);
    unsigned complete = 0;

    for (unsigned s = 1; s <= SAMPLE_COUNT; ++s) {
        uint32_t managed_camera = 0, native_camera = 0;
        uint8_t view_dirty = 0, projection_dirty = 0;
        unsigned char view_raw[MATRIX_BYTES], projection_raw[MATRIX_BYTES];
        int view_ok, projection_ok;

        /* Re-read manager and camera pointers each sample to avoid stale object reuse. */
        if (!read_u32((uintptr_t)match_game + MATCH_CAMERA_MANAGER, &camera_manager) ||
            !ptr_ok(camera_manager) ||
            !resolve_native_camera(camera_manager, &managed_camera, &native_camera)) {
            printf("\nSAMPLE,%u\nCAMERA_CHAIN_STATUS,FAILED\n", s);
            if (s != SAMPLE_COUNT) usleep(SAMPLE_INTERVAL_US);
            continue;
        }

        view_ok = read_mem((uintptr_t)native_camera + VIEW_MATRIX_OFFSET,
                           view_raw, sizeof(view_raw));
        projection_ok = read_mem((uintptr_t)native_camera + PROJECTION_MATRIX_OFFSET,
                                 projection_raw, sizeof(projection_raw));
        int dirty_flags_ok =
            read_u8((uintptr_t)native_camera + VIEW_DIRTY_OFFSET, &view_dirty) &&
            read_u8((uintptr_t)native_camera + PROJECTION_DIRTY_OFFSET,
                    &projection_dirty);

        printf("\nSAMPLE,%u\nELAPSED_MS,%" PRIu64 "\n", s, elapsed_ms(&start));
        printf("CAMERA_MANAGER,0x%08" PRIx32 "\n", camera_manager);
        printf("MANAGED_CAMERA,0x%08" PRIx32 "\n", managed_camera);
        printf("NATIVE_CAMERA,0x%08" PRIx32 "\n", native_camera);
        printf("DIRTY_FLAG_READ_STATUS,%s\n", dirty_flags_ok ? "EXACT" : "FAILED");
        printf("VIEW_DIRTY_FLAG,%u\n", view_dirty);
        printf("PROJECTION_DIRTY_FLAG,%u\n", projection_dirty);
        printf("VIEW_READ_STATUS,%s\n", view_ok ? "EXACT_64_BYTES" : "FAILED");
        printf("PROJECTION_READ_STATUS,%s\n",
               projection_ok ? "EXACT_64_BYTES" : "FAILED");

        if (view_ok) {
            printf("VIEW_MATRIX_ADDRESS,0x%08" PRIx32 "\n",
                   native_camera + VIEW_MATRIX_OFFSET);
            if (have_previous)
                printf("VIEW_CHANGED_FROM_PREVIOUS,%s\n",
                       memcmp(view_raw, previous_view, MATRIX_BYTES) ? "YES" : "NO");
            print_matrix("VIEW_MATRIX", view_raw);
            memcpy(previous_view, view_raw, MATRIX_BYTES);
        }
        if (projection_ok) {
            printf("PROJECTION_MATRIX_ADDRESS,0x%08" PRIx32 "\n",
                   native_camera + PROJECTION_MATRIX_OFFSET);
            if (have_previous)
                printf("PROJECTION_CHANGED_FROM_PREVIOUS,%s\n",
                       memcmp(projection_raw, previous_projection, MATRIX_BYTES)
                           ? "YES" : "NO");
            print_matrix("PROJECTION_MATRIX", projection_raw);
            memcpy(previous_projection, projection_raw, MATRIX_BYTES);
        }

        if (view_ok && projection_ok) {
            complete++;
            have_previous = 1;
        }
        if (s != SAMPLE_COUNT) usleep(SAMPLE_INTERVAL_US);
    }

    printf("\nCOMPLETE_MATRIX_SNAPSHOTS,%u\n", complete);
    printf("EXPECTED_MATRIX_SNAPSHOTS,%u\n", SAMPLE_COUNT);
    printf("TEST_STATUS,%s\n", complete == SAMPLE_COUNT ? "COMPLETE" : "PARTIAL");
    close(g_fd);
    return complete == SAMPLE_COUNT ? 0 : 1;
}
