/*
 * th_world_position_view_freshness_probe.c
 * Bounded read-only validation for Free Fire TH (ARM32 / ELF32).
 *
 * Questions:
 *   1) Do PlayerNetwork Candidate-A positions behave as world positions
 *      when their Transform parent index is -1?
 *   2) Does the raw native Camera View cache track camera rotation, and how
 *      does that correlate with the View dirty byte?
 *
 * Capture: 24 samples, 250 ms apart (~6 seconds).
 * Keep the local player stationary. Rotate the camera gently for the first
 * 3 seconds, then stop rotating for the remaining 3 seconds.
 *
 * No Unity methods are called. No writes, hooks, patches, or overlay.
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
#define MAX_PLAYERS 128u
#define MAX_SCAN 10000u
#define ENTRY_STRIDE 0x10u
#define RECORD_STRIDE 0x30u
#define SAMPLE_COUNT 24
#define SAMPLE_INTERVAL_US 250000

#define GF_GOT_RVA 0x0A150120u
#define GF_TYPEINFO_RVA 0x0A3E7334u
#define CLASS_STATIC_FIELDS 0x5Cu
#define CLASS_NAME 0x08u
#define CURRENT_MATCH_GAME 0x04u
#define MATCH_OBJECT 0x50u
#define MATCH_LOCAL_PLAYER 0x94u
#define MATCH_REPLICATION_DICT 0x6Cu
#define MATCH_CAMERA_MANAGER 0x78u

#define DICT_ENTRIES 0x0Cu
#define DICT_COUNT 0x10u
#define ARRAY_LENGTH 0x0Cu
#define ARRAY_DATA 0x10u
#define ENTRY_HASH 0x00u
#define ENTRY_VALUE 0x0Cu

#define PLAYER_TRANSFORM 0x38u
#define MANAGED_NATIVE 0x08u
#define NATIVE_HIERARCHY 0x1Cu
#define NATIVE_INDEX 0x20u
#define HIERARCHY_MATRIX_LIST 0x18u
#define HIERARCHY_PARENT_LIST 0x1Cu

#define MANAGER_GAME_CAMERA 0x10u
#define MANAGED_CAMERA_NATIVE 0x08u
#define CAMERA_VIEW 0x60u
#define CAMERA_PROJECTION 0xA0u
#define CAMERA_VIEW_DIRTY 0x49Eu
#define CAMERA_PROJECTION_DIRTY 0x49Cu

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

typedef struct {
    uint32_t object;
    uint32_t dict_index;
    float xyz[3];
    int32_t parent;
    uint32_t transform_index;
    uint32_t hierarchy;
    int valid;
} Player;

static int g_fd = -1;
static pid_t g_pid = -1;

static int ptr_ok(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u && (p & 3u) == 0;
}
static int str_ptr_ok(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u;
}
static int read_mem(uintptr_t addr, void *out, size_t size) {
    CopyMemory q;
    memset(&q, 0, sizeof(q));
    q.pid = g_pid; q.addr = addr; q.buffer = out; q.size = size;
    errno = 0;
    int r = ioctl(g_fd, OP_READ_MEM, &q);
    if (r != (int)size) {
        fprintf(stderr, "READ_FAIL,0x%08" PRIxPTR ",%zu,%d,%d\n",
                addr, size, r, errno);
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
    *v = 0.0f; return read_mem(a, v, sizeof(*v));
}
static int get_module_base(const char *name, uintptr_t *base) {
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
static pid_t find_pid(void) {
    FILE *f = popen("ps -A -o PID,NAME", "r");
    if (!f) return -1;
    char line[512], name[256];
    int p = 0;
    pid_t found = -1;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%d %255s", &p, name) != 2) continue;
        if (!strcmp(name, "com.dts.freefireth") ||
            !strncmp(name, "com.dts.freefireth:", 19)) {
            found = (pid_t)p;
            break;
        }
    }
    pclose(f);
    return found;
}
static int read_remote_string(uint32_t p, char *out, size_t cap) {
    if (!str_ptr_ok(p) || cap < 2) return 0;
    for (size_t i = 0; i < cap - 1; ++i) {
        char c = 0;
        if (!read_mem((uintptr_t)p + i, &c, 1)) return 0;
        out[i] = c;
        if (c == '\0') return 1;
    }
    out[cap - 1] = '\0';
    return 1;
}
static int resolve_context(uintptr_t il2cpp, uint32_t *match,
                           uint32_t *match_obj, uint32_t *local,
                           uint32_t *entries, uint32_t *count,
                           uint32_t *length) {
    uint32_t got = 0, klass = 0, statics = 0, dict = 0;
    uint64_t slot = (uint64_t)il2cpp + GF_GOT_RVA;
    uint64_t cell = (uint64_t)il2cpp + GF_TYPEINFO_RVA;
    if (slot > UINT32_MAX || cell > UINT32_MAX ||
        !ru32((uintptr_t)slot, &got) || got != (uint32_t)cell ||
        !ru32(got, &klass) || !ptr_ok(klass) ||
        !ru32((uintptr_t)klass + CLASS_STATIC_FIELDS, &statics) ||
        !ptr_ok(statics) ||
        !ru32((uintptr_t)statics + CURRENT_MATCH_GAME, match) ||
        !ptr_ok(*match) ||
        !ru32((uintptr_t)*match + MATCH_OBJECT, match_obj) ||
        !ptr_ok(*match_obj) ||
        !ru32((uintptr_t)*match_obj + MATCH_LOCAL_PLAYER, local) ||
        !ptr_ok(*local) ||
        !ru32((uintptr_t)*match + MATCH_REPLICATION_DICT, &dict) ||
        !ptr_ok(dict) ||
        !ru32((uintptr_t)dict + DICT_ENTRIES, entries) ||
        !ptr_ok(*entries) ||
        !ru32((uintptr_t)dict + DICT_COUNT, count) ||
        !ru32((uintptr_t)*entries + ARRAY_LENGTH, length) ||
        *count > *length || *length > MAX_SCAN) return 0;
    return 1;
}
static int read_player_position(uint32_t player, Player *p) {
    uint32_t managed = 0, native = 0, hierarchy = 0, index = 0;
    uint32_t matrix_list = 0, parent_list = 0, parent = 0;
    if (!ru32((uintptr_t)player + PLAYER_TRANSFORM, &managed) ||
        !ptr_ok(managed) ||
        !ru32((uintptr_t)managed + MANAGED_NATIVE, &native) ||
        !ptr_ok(native) ||
        !ru32((uintptr_t)native + NATIVE_HIERARCHY, &hierarchy) ||
        !ptr_ok(hierarchy) ||
        !ru32((uintptr_t)native + NATIVE_INDEX, &index) ||
        index >= 8192u ||
        !ru32((uintptr_t)hierarchy + HIERARCHY_MATRIX_LIST, &matrix_list) ||
        !ptr_ok(matrix_list) ||
        !ru32((uintptr_t)hierarchy + HIERARCHY_PARENT_LIST, &parent_list) ||
        !ptr_ok(parent_list)) return 0;

    uint64_t rec = (uint64_t)matrix_list + (uint64_t)index * RECORD_STRIDE;
    uint64_t par = (uint64_t)parent_list + (uint64_t)index * 4u;
    if (rec > UINT32_MAX || par > UINT32_MAX ||
        !rf32((uintptr_t)rec + 0x00, &p->xyz[0]) ||
        !rf32((uintptr_t)rec + 0x04, &p->xyz[1]) ||
        !rf32((uintptr_t)rec + 0x08, &p->xyz[2]) ||
        !ru32((uintptr_t)par, &parent)) return 0;

    if (!isfinite(p->xyz[0]) || !isfinite(p->xyz[1]) ||
        !isfinite(p->xyz[2])) return 0;
    p->parent = (int32_t)parent;
    p->transform_index = index;
    p->hierarchy = hierarchy;
    p->valid = 1;
    return 1;
}
static size_t enumerate_players(uint32_t entries, uint32_t length,
                                uint32_t local, Player *out, size_t cap) {
    size_t n = 0;
    for (uint32_t i = 0; i < length && i < MAX_SCAN; ++i) {
        uint64_t ea = (uint64_t)entries + ARRAY_DATA +
                      (uint64_t)i * ENTRY_STRIDE;
        if (ea > UINT32_MAX) break;
        uint32_t hash = 0, obj = 0, klass = 0, namep = 0;
        if (!ru32((uintptr_t)ea + ENTRY_HASH, &hash) ||
            (int32_t)hash < 0 ||
            !ru32((uintptr_t)ea + ENTRY_VALUE, &obj) || !ptr_ok(obj) ||
            !ru32(obj, &klass) || !ptr_ok(klass) ||
            !ru32((uintptr_t)klass + CLASS_NAME, &namep)) continue;

        char name[64] = {0};
        /* IL2CPP class-name char* may be unaligned: range check only. */
        if (!read_remote_string(namep, name, sizeof(name)) ||
            strcmp(name, "PlayerNetwork")) continue;
        if (n >= cap) break;

        Player *p = &out[n++];
        memset(p, 0, sizeof(*p));
        p->object = obj;
        p->dict_index = i;
        p->valid = read_player_position(obj, p);
        (void)local;
    }
    return n;
}
static int resolve_camera(uint32_t match, uint32_t *native_camera) {
    uint32_t manager = 0, managed = 0, native = 0;
    if (!ru32((uintptr_t)match + MATCH_CAMERA_MANAGER, &manager) ||
        !ptr_ok(manager) ||
        !ru32((uintptr_t)manager + MANAGER_GAME_CAMERA, &managed) ||
        !ptr_ok(managed) ||
        !ru32((uintptr_t)managed + MANAGED_CAMERA_NATIVE, &native) ||
        !ptr_ok(native)) return 0;
    *native_camera = native;
    return 1;
}
static int read_camera_snapshot(uint32_t cam, float view[16],
                                float proj[16], uint8_t *vd, uint8_t *pd) {
    return read_mem((uintptr_t)cam + CAMERA_VIEW, view, 16 * sizeof(float)) &&
           read_mem((uintptr_t)cam + CAMERA_PROJECTION, proj, 16 * sizeof(float)) &&
           ru8((uintptr_t)cam + CAMERA_VIEW_DIRTY, vd) &&
           ru8((uintptr_t)cam + CAMERA_PROJECTION_DIRTY, pd);
}
static void camera_world_position(const float m[16], float out[3]) {
    /* Inverse rigid-view translation: cameraWorld = -R(transpose) * t. */
    out[0] = -(m[0] * m[12] + m[1] * m[13] + m[2] * m[14]);
    out[1] = -(m[4] * m[12] + m[5] * m[13] + m[6] * m[14]);
    out[2] = -(m[8] * m[12] + m[9] * m[13] + m[10] * m[14]);
}
static float distance3(const float a[3], const float b[3]) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x*x + y*y + z*z);
}
static float max_delta(const float a[16], const float b[16]) {
    float d = 0.0f;
    for (int i = 0; i < 16; ++i) {
        float x = fabsf(a[i] - b[i]);
        if (x > d) d = x;
    }
    return d;
}
static int all_finite(const float a[16]) {
    for (int i = 0; i < 16; ++i) if (!isfinite(a[i])) return 0;
    return 1;
}
int main(void) {
    printf("TEST,TH_WORLD_POSITION_VIEW_FRESHNESS_PROBE\n");
    printf("MODE,READ_ONLY\nTARGET_PACKAGE,com.dts.freefireth\nTARGET_ABI,ARM32_ELF32\n");
    printf("SAMPLE_COUNT,%d\nSAMPLE_INTERVAL_US,%d\n", SAMPLE_COUNT, SAMPLE_INTERVAL_US);

    g_pid = find_pid();
    if (g_pid <= 0) { fprintf(stderr, "TARGET_NOT_FOUND\n"); return 1; }
    printf("PID,%d\n", g_pid);
    g_fd = open(DEVICE, O_RDWR);
    if (g_fd < 0) {
        fprintf(stderr, "DRIVER_OPEN_FAIL,%d,%s\n", errno, strerror(errno));
        return 1;
    }

    uintptr_t il2cpp = 0;
    if (!get_module_base("libil2cpp.so", &il2cpp)) {
        close(g_fd); return 1;
    }

    float previous_view[16] = {0}, previous_proj[16] = {0};
    float previous_local[3] = {0};
    uint32_t first_cam = 0, last_cam = 0;
    int have_previous = 0;
    unsigned dirty_view_count = 0, clean_view_count = 0;
    unsigned view_changed_dirty = 0, view_changed_clean = 0;
    unsigned root_count = 0, nonroot_count = 0, position_fail_count = 0;
    float min_camera_local = INFINITY, max_camera_local = 0.0f;

    for (int sample = 0; sample < SAMPLE_COUNT; ++sample) {
        uint32_t match = 0, match_obj = 0, local = 0;
        uint32_t entries = 0, count = 0, length = 0;
        if (!resolve_context(il2cpp, &match, &match_obj, &local,
                             &entries, &count, &length)) {
            printf("SAMPLE,%d,CONTEXT_READ_FAILED\n", sample);
            usleep(SAMPLE_INTERVAL_US);
            continue;
        }

        uint32_t cam = 0;
        if (!resolve_camera(match, &cam)) {
            printf("SAMPLE,%d,CAMERA_CHAIN_FAILED\n", sample);
            usleep(SAMPLE_INTERVAL_US);
            continue;
        }

        float view[16], proj[16], cam_pos[3];
        uint8_t vd = 0, pd = 0;
        if (!read_camera_snapshot(cam, view, proj, &vd, &pd) ||
            !all_finite(view) || !all_finite(proj)) {
            printf("SAMPLE,%d,MATRIX_READ_OR_FINITE_FAILED\n", sample);
            usleep(SAMPLE_INTERVAL_US);
            continue;
        }
        camera_world_position(view, cam_pos);

        Player players[MAX_PLAYERS];
        size_t n = enumerate_players(entries, length, local, players, MAX_PLAYERS);
        Player *lp = NULL;
        for (size_t i = 0; i < n; ++i)
            if (players[i].object == local) { lp = &players[i]; break; }

        if (sample == 0) {
            first_cam = cam;
            printf("MATCH_GAME,0x%08" PRIx32 "\nMATCH_OBJECT,0x%08" PRIx32
                   "\nLOCAL_PLAYER,0x%08" PRIx32 "\nREPLICATION_COUNT,%" PRIu32
                   "\nDICTIONARY_ARRAY_LENGTH,%" PRIu32 "\nPLAYERNETWORK_COUNT,%zu\n",
                   match, match_obj, local, count, length, n);
            for (size_t i = 0; i < n; ++i) {
                Player *p = &players[i];
                printf("ENTITY,%zu,DICT_INDEX,%" PRIu32 ",PTR,0x%08" PRIx32
                       ",LOCAL,%s,", i, p->dict_index, p->object,
                       p->object == local ? "YES" : "NO");
                if (!p->valid) {
                    printf("POSITION,READ_FAILED\n");
                    position_fail_count++;
                    continue;
                }
                printf("PARENT_INDEX,%" PRId32 ",ROOT,%s,XYZ,%.5f,%.5f,%.5f\n",
                       p->parent, p->parent == -1 ? "YES" : "NO",
                       p->xyz[0], p->xyz[1], p->xyz[2]);
                if (p->parent == -1) root_count++; else nonroot_count++;
            }
            printf("ENTITY_PARENT_SUMMARY,ROOT,%u,NONROOT,%u,POSITION_FAILURES,%u\n",
                   root_count, nonroot_count, position_fail_count);
            printf("WORLD_POSITION_TEST,LOCAL_PLAYER_VS_INVERTED_VIEW_CAMERA_POSITION\n");
            printf("VIEW_FRESHNESS_TEST,RAW_VIEW_MATRIX_DELTA_VS_VIEW_DIRTY_BYTE\n");
        }

        if (!lp || !lp->valid) {
            printf("SAMPLE,%d,LOCAL_TRANSFORM_NOT_FOUND_OR_INVALID\n", sample);
            usleep(SAMPLE_INTERVAL_US);
            continue;
        }

        float local_delta = 0.0f;
        float view_delta = -1.0f, proj_delta = -1.0f;
        if (have_previous) {
            local_delta = distance3(lp->xyz, previous_local);
            view_delta = max_delta(view, previous_view);
            proj_delta = max_delta(proj, previous_proj);
            if (view_delta > 0.0001f) {
                if (vd) view_changed_dirty++; else view_changed_clean++;
            }
        }
        if (vd) dirty_view_count++; else clean_view_count++;

        float cam_local = distance3(cam_pos, lp->xyz);
        if (cam_local < min_camera_local) min_camera_local = cam_local;
        if (cam_local > max_camera_local) max_camera_local = cam_local;

        printf("SAMPLE,%d,CAMERA,0x%08" PRIx32
               ",VIEW_DIRTY,%u,PROJECTION_DIRTY,%u"
               ",VIEW_MAX_DELTA,%.8f,PROJECTION_MAX_DELTA,%.8f"
               ",LOCAL_XYZ,%.5f,%.5f,%.5f"
               ",LOCAL_POSITION_DELTA,%.6f"
               ",CAMERA_WORLD_XYZ,%.5f,%.5f,%.5f"
               ",CAMERA_LOCAL_DISTANCE,%.5f\n",
               sample, cam, vd, pd, view_delta, proj_delta,
               lp->xyz[0], lp->xyz[1], lp->xyz[2], local_delta,
               cam_pos[0], cam_pos[1], cam_pos[2], cam_local);

        memcpy(previous_view, view, sizeof(view));
        memcpy(previous_proj, proj, sizeof(proj));
        memcpy(previous_local, lp->xyz, sizeof(previous_local));
        last_cam = cam;
        have_previous = 1;
        if (sample == SAMPLE_COUNT - 1) {
            printf("CAMERA_POINTER_CHANGED,%s\n",
                   previous_cam == cam ? "NO" : "YES");
        }
        usleep(SAMPLE_INTERVAL_US);
    }

    printf("CAMERA_POINTER_CHANGED,%s\\n", first_cam == last_cam ? "NO" : "YES");
    printf("SUMMARY,VIEW_DIRTY_SAMPLES,%u,VIEW_CLEAN_SAMPLES,%u"
           ",VIEW_CHANGED_WHILE_DIRTY,%u,VIEW_CHANGED_WHILE_CLEAN,%u\n",
           dirty_view_count, clean_view_count, view_changed_dirty, view_changed_clean);
    if (isfinite(min_camera_local))
        printf("CAMERA_LOCAL_DISTANCE_RANGE,%.5f,%.5f\n",
               min_camera_local, max_camera_local);
    printf("LIMITATIONS,RAW_CACHE_ONLY_NO_UNITY_REFRESH_NO_ENGINE_CALLS\n");
    printf("NO_WRITES_HOOKS_PATCHES,YES\nTEST_STATUS,READ_ONLY_COMPLETE\n");
    close(g_fd);
    return 0;
}
