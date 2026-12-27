/*
 * player_world_to_screen_probe.c
 *
 * Read-only integration probe for Free Fire TH ARM32:
 *   replication PlayerNetwork -> Transform hierarchy -> candidate world position
 *   native Camera View/Projection -> manual World-to-Screen coordinates.
 *
 * It does not invoke Unity methods, write process memory, hook, patch, or draw.
 * The hierarchy composition is reported as a candidate result for runtime
 * validation; raw local position and parent depth are also emitted separately.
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
#define CLASS_NAME_OFFSET        0x08u
#define CLASS_STATIC_FIELDS      0x5Cu
#define CURRENT_MATCH_GAME       0x04u
#define MATCH_OBJECT             0x50u
#define MATCH_LOCAL_PLAYER       0x94u
#define MATCH_REPLICATION_DICT   0x6Cu
#define MATCH_CAMERA_MANAGER     0x78u

#define DICT_ENTRIES             0x0Cu
#define DICT_COUNT               0x10u
#define ARRAY_LENGTH             0x0Cu
#define ARRAY_DATA               0x10u
#define ENTRY_STRIDE             0x10u
#define ENTRY_HASH               0x00u
#define ENTRY_VALUE              0x0Cu

#define PLAYER_AVATAR_MANAGER    0x544u
#define AVATAR_MANAGER_AVATAR    0xA8u
#define AVATAR_UMA_DATA          0x14u
#define UMA_IS_LOCAL_PLAYER      0x58u
#define UMA_IS_TEAMMATE          0x59u

#define PLAYER_TRANSFORM_OFFSET  0x38u
#define MANAGED_NATIVE_OFFSET    0x08u
#define NATIVE_HIERARCHY_OFFSET  0x1Cu
#define NATIVE_INDEX_OFFSET      0x20u
#define HIERARCHY_MATRIX_OFFSET  0x18u
#define HIERARCHY_PARENT_OFFSET  0x1Cu
#define TRANSFORM_RECORD_SIZE    0x30u
#define MAX_TRANSFORM_INDEX      20000u
#define MAX_TRANSFORM_DEPTH      64u

#define MANAGER_GAME_CAMERA      0x10u
#define CAMERA_CACHED_NATIVE     0x08u
#define CAMERA_VIEW_MATRIX       0x60u
#define CAMERA_PROJECTION_MATRIX 0xA0u
#define CAMERA_NORMALIZED_RECT   0x3B4u
#define DISPLAY_SINGLETON_RVA    0x00F258D4u
#define DISPLAY_WIDTH_OFFSET     0xD0u
#define DISPLAY_HEIGHT_OFFSET    0xD4u

#define MAX_PLAYERS              128u
#define SAMPLE_COUNT             5u
#define SAMPLE_INTERVAL_US       250000u
#define W_EPSILON                0.00001f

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

typedef struct {
    uint32_t object;
    uint32_t dictionary_index;
    uint8_t local_flag;
    uint8_t teammate_flag;
    int local_flag_valid;
    int teammate_flag_valid;
    int local_pointer_match;
} PlayerEntry;

typedef struct {
    float x, y, z;
} Vec3;

typedef struct {
    float x, y, z, w;
} Vec4;

typedef struct {
    Vec3 position;
    Vec4 rotation;
    Vec3 scale;
} TransformRecord;

typedef struct {
    float x, y, width, height;
} Rect;

typedef struct {
    float view[16];
    float projection[16];
    Rect normalized_rect;
    uint32_t width;
    uint32_t height;
} CameraSnapshot;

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

static int get_module_base(const char *module, uintptr_t *base) {
    ModuleBase req;
    memset(&req, 0, sizeof(req));
    char name[64];
    size_t n = strlen(module);
    if (!n || n >= sizeof(name)) return 0;
    memcpy(name, module, n + 1);
    req.pid = g_pid;
    req.name = name;
    errno = 0;
    int ret = ioctl(g_fd, OP_MODULE_BASE, &req);
    if (ret != 0 || req.base == 0) {
        fprintf(stderr, "MODULE_BASE_FAILED,module=%s,ret=%d,errno=%d\n",
                module, ret, errno);
        return 0;
    }
    *base = req.base;
    printf("%s_BASE,0x%08" PRIxPTR "\n", module, *base);
    return 1;
}

static int read_remote_string(uint32_t address, char *out, size_t cap) {
    if (!ptr_ok(address) || cap < 2) return 0;
    for (size_t i = 0; i < cap - 1; ++i) {
        char ch = 0;
        if (!read_mem((uintptr_t)address + i, &ch, 1)) return 0;
        out[i] = ch;
        if (ch == '\0') return 1;
    }
    out[cap - 1] = '\0';
    return 1;
}

static int resolve_context(uint32_t *match_game,
                           uint32_t *match_object,
                           uint32_t *local_player,
                           uint32_t *entries,
                           uint32_t *count,
                           uint32_t *length,
                           uintptr_t *il2cpp_base,
                           uintptr_t *unity_base) {
    uint32_t got_value = 0, facade_class = 0, static_fields = 0;
    uint32_t dictionary = 0;
    uint64_t got_slot, typeinfo_cell;

    if (!get_module_base("libil2cpp.so", il2cpp_base) ||
        !get_module_base("libunity.so", unity_base)) return 0;

    got_slot = (uint64_t)*il2cpp_base + GAMEFACADE_GOT_RVA;
    typeinfo_cell = (uint64_t)*il2cpp_base + GAMEFACADE_TYPEINFO_RVA;
    if (got_slot > UINT32_MAX || typeinfo_cell > UINT32_MAX ||
        !read_u32((uintptr_t)got_slot, &got_value) ||
        got_value != (uint32_t)typeinfo_cell ||
        !read_u32(got_value, &facade_class) || !ptr_ok(facade_class) ||
        !read_u32((uintptr_t)facade_class + CLASS_STATIC_FIELDS, &static_fields) ||
        !ptr_ok(static_fields) ||
        !read_u32((uintptr_t)static_fields + CURRENT_MATCH_GAME, match_game) ||
        !ptr_ok(*match_game) ||
        !read_u32((uintptr_t)*match_game + MATCH_OBJECT, match_object) ||
        !ptr_ok(*match_object) ||
        !read_u32((uintptr_t)*match_object + MATCH_LOCAL_PLAYER, local_player) ||
        !read_u32((uintptr_t)*match_game + MATCH_REPLICATION_DICT, &dictionary) ||
        !ptr_ok(dictionary) ||
        !read_u32((uintptr_t)dictionary + DICT_ENTRIES, entries) ||
        !ptr_ok(*entries) ||
        !read_u32((uintptr_t)dictionary + DICT_COUNT, count) ||
        !read_u32((uintptr_t)*entries + ARRAY_LENGTH, length) ||
        *count > MAX_TRANSFORM_INDEX || *length > MAX_TRANSFORM_INDEX ||
        *count > *length) {
        fprintf(stderr, "MATCH_OR_REPLICATION_CONTEXT_INVALID\n");
        return 0;
    }

    printf("GAMEFACADE_CLASS,0x%08" PRIx32 "\n", facade_class);
    printf("STATIC_FIELDS,0x%08" PRIx32 "\n", static_fields);
    printf("MATCH_GAME,0x%08" PRIx32 "\n", *match_game);
    printf("MATCH_OBJECT,0x%08" PRIx32 "\n", *match_object);
    printf("LOCAL_PLAYER_POINTER,0x%08" PRIx32 "\n", *local_player);
    printf("REPLICATION_ENTRIES,0x%08" PRIx32 "\n", *entries);
    printf("DICTIONARY_COUNT,%" PRIu32 "\n", *count);
    printf("DICTIONARY_ARRAY_LENGTH,%" PRIu32 "\n", *length);
    return 1;
}

static int resolve_identity(uint32_t player, PlayerEntry *out) {
    uint32_t manager = 0, avatar = 0, uma = 0;
    if (!read_u32((uintptr_t)player + PLAYER_AVATAR_MANAGER, &manager) ||
        !ptr_ok(manager) ||
        !read_u32((uintptr_t)manager + AVATAR_MANAGER_AVATAR, &avatar) ||
        !ptr_ok(avatar) ||
        !read_u32((uintptr_t)avatar + AVATAR_UMA_DATA, &uma) ||
        !ptr_ok(uma)) return 0;
    if (!read_u8((uintptr_t)uma + UMA_IS_LOCAL_PLAYER, &out->local_flag) ||
        !read_u8((uintptr_t)uma + UMA_IS_TEAMMATE, &out->teammate_flag))
        return 0;
    out->local_flag_valid = 1;
    out->teammate_flag_valid = 1;
    return 1;
}

static size_t enumerate_players(uint32_t entries, uint32_t length,
                                uint32_t local_player,
                                PlayerEntry *players, size_t capacity) {
    size_t found = 0;
    for (uint32_t i = 0; i < length; ++i) {
        uint64_t entry = (uint64_t)entries + ARRAY_DATA +
                         (uint64_t)i * ENTRY_STRIDE;
        if (entry > UINT32_MAX) break;
        uint32_t hash = 0, object = 0, klass = 0, name_ptr = 0;
        if (!read_u32((uintptr_t)entry + ENTRY_HASH, &hash) ||
            (int32_t)hash < 0 ||
            !read_u32((uintptr_t)entry + ENTRY_VALUE, &object) ||
            !ptr_ok(object) ||
            !read_u32(object, &klass) || !ptr_ok(klass) ||
            !read_u32((uintptr_t)klass + CLASS_NAME_OFFSET, &name_ptr))
            continue;
        char class_name[96] = {0};
        if (!read_remote_string(name_ptr, class_name, sizeof(class_name)) ||
            strcmp(class_name, "PlayerNetwork") != 0) continue;
        if (found >= capacity) {
            fprintf(stderr, "PLAYER_CAPACITY_REACHED,%zu\n", capacity);
            break;
        }
        PlayerEntry *p = &players[found++];
        memset(p, 0, sizeof(*p));
        p->object = object;
        p->dictionary_index = i;
        p->local_pointer_match = local_player && object == local_player;
        (void)resolve_identity(object, p);
    }
    return found;
}

static const char *identity_label(const PlayerEntry *p) {
    if (p->local_pointer_match) return "LOCAL";
    if (p->local_flag_valid && p->local_flag == 1) return "LOCAL_FLAG";
    if (p->local_flag_valid && p->local_flag == 0 &&
        p->teammate_flag_valid && p->teammate_flag == 1) return "TEAMMATE";
    if (p->local_flag_valid && p->local_flag == 0 &&
        p->teammate_flag_valid && p->teammate_flag == 0) return "NOT_TEAMMATE";
    return "UNKNOWN";
}

static int read_transform_record(uint32_t matrix_list, uint32_t index,
                                 TransformRecord *record) {
    uint64_t address = (uint64_t)matrix_list +
                       (uint64_t)index * TRANSFORM_RECORD_SIZE;
    if (address > UINT32_MAX) return 0;
    unsigned char raw[TRANSFORM_RECORD_SIZE];
    if (!read_mem((uintptr_t)address, raw, sizeof(raw))) return 0;
    memcpy(&record->position, raw, 12);
    memcpy(&record->rotation, raw + 0x10, 16);
    memcpy(&record->scale, raw + 0x20, 12);
    const float values[] = {
        record->position.x, record->position.y, record->position.z,
        record->rotation.x, record->rotation.y,
        record->rotation.z, record->rotation.w,
        record->scale.x, record->scale.y, record->scale.z
    };
    for (size_t i = 0; i < sizeof(values)/sizeof(values[0]); ++i)
        if (!isfinite(values[i])) return 0;
    return 1;
}

static Vec3 apply_parent(Vec3 p, const TransformRecord *t) {
    float x = p.x * t->scale.x;
    float y = p.y * t->scale.y;
    float z = p.z * t->scale.z;
    float qx = t->rotation.x, qy = t->rotation.y;
    float qz = t->rotation.z, qw = t->rotation.w;

    float tx = 2.0f * (qy * z - qz * y);
    float ty = 2.0f * (qz * x - qx * z);
    float tz = 2.0f * (qx * y - qy * x);

    Vec3 out;
    out.x = t->position.x + x + qw * tx + (qy * tz - qz * ty);
    out.y = t->position.y + y + qw * ty + (qz * tx - qx * tz);
    out.z = t->position.z + z + qw * tz + (qx * ty - qy * tx);
    return out;
}

static int get_world_position(uint32_t player, Vec3 *local_pos,
                              Vec3 *world_pos, unsigned *depth_out) {
    uint32_t managed = 0, native = 0, hierarchy = 0, index = 0;
    uint32_t matrix_list = 0, parent_list = 0;
    if (!read_u32((uintptr_t)player + PLAYER_TRANSFORM_OFFSET, &managed) ||
        !ptr_ok(managed) ||
        !read_u32((uintptr_t)managed + MANAGED_NATIVE_OFFSET, &native) ||
        !ptr_ok(native) ||
        !read_u32((uintptr_t)native + NATIVE_HIERARCHY_OFFSET, &hierarchy) ||
        !ptr_ok(hierarchy) ||
        !read_u32((uintptr_t)native + NATIVE_INDEX_OFFSET, &index) ||
        index >= MAX_TRANSFORM_INDEX ||
        !read_u32((uintptr_t)hierarchy + HIERARCHY_MATRIX_OFFSET, &matrix_list) ||
        !ptr_ok(matrix_list) ||
        !read_u32((uintptr_t)hierarchy + HIERARCHY_PARENT_OFFSET, &parent_list) ||
        !ptr_ok(parent_list)) return 0;

    TransformRecord self;
    if (!read_transform_record(matrix_list, index, &self)) return 0;
    *local_pos = self.position;
    *world_pos = self.position;

    uint64_t parent_slot = (uint64_t)parent_list + (uint64_t)index * 4u;
    if (parent_slot > UINT32_MAX) return 0;
    uint32_t parent_raw = 0;
    if (!read_u32((uintptr_t)parent_slot, &parent_raw)) return 0;
    int32_t parent = (int32_t)parent_raw;

    uint32_t visited[MAX_TRANSFORM_DEPTH];
    unsigned depth = 0;
    while (parent >= 0) {
        if ((uint32_t)parent >= MAX_TRANSFORM_INDEX ||
            depth >= MAX_TRANSFORM_DEPTH) return 0;
        for (unsigned j = 0; j < depth; ++j)
            if (visited[j] == (uint32_t)parent) return 0;
        visited[depth++] = (uint32_t)parent;

        TransformRecord parent_record;
        if (!read_transform_record(matrix_list, (uint32_t)parent,
                                   &parent_record)) return 0;
        *world_pos = apply_parent(*world_pos, &parent_record);

        parent_slot = (uint64_t)parent_list + (uint64_t)(uint32_t)parent * 4u;
        if (parent_slot > UINT32_MAX ||
            !read_u32((uintptr_t)parent_slot, &parent_raw)) return 0;
        parent = (int32_t)parent_raw;
    }

    *depth_out = depth;
    return isfinite(world_pos->x) && isfinite(world_pos->y) &&
           isfinite(world_pos->z);
}

static int finite_matrix(const float m[16]) {
    for (unsigned i = 0; i < 16; ++i)
        if (!isfinite(m[i])) return 0;
    return 1;
}

static int read_camera_snapshot(uintptr_t unity_base, uint32_t match_game,
                                CameraSnapshot *cam,
                                uint32_t *manager_out,
                                uint32_t *managed_camera_out,
                                uint32_t *native_camera_out) {
    uint32_t manager = 0, managed = 0, native = 0;
    if (!read_u32((uintptr_t)match_game + MATCH_CAMERA_MANAGER, &manager) ||
        !ptr_ok(manager) ||
        !read_u32((uintptr_t)manager + MANAGER_GAME_CAMERA, &managed) ||
        !ptr_ok(managed) ||
        !read_u32((uintptr_t)managed + CAMERA_CACHED_NATIVE, &native) ||
        !ptr_ok(native)) return 0;

    if (!read_mem((uintptr_t)native + CAMERA_VIEW_MATRIX,
                  cam->view, sizeof(cam->view)) ||
        !read_mem((uintptr_t)native + CAMERA_PROJECTION_MATRIX,
                  cam->projection, sizeof(cam->projection)) ||
        !read_mem((uintptr_t)native + CAMERA_NORMALIZED_RECT,
                  &cam->normalized_rect, sizeof(cam->normalized_rect)))
        return 0;

    uint64_t singleton_slot = (uint64_t)unity_base + DISPLAY_SINGLETON_RVA;
    uint32_t display = 0;
    if (singleton_slot > UINT32_MAX ||
        !read_u32((uintptr_t)singleton_slot, &display) ||
        !ptr_ok(display) ||
        !read_u32((uintptr_t)display + DISPLAY_WIDTH_OFFSET, &cam->width) ||
        !read_u32((uintptr_t)display + DISPLAY_HEIGHT_OFFSET, &cam->height))
        return 0;

    if (!cam->width || !cam->height ||
        !finite_matrix(cam->view) || !finite_matrix(cam->projection) ||
        !isfinite(cam->normalized_rect.x) ||
        !isfinite(cam->normalized_rect.y) ||
        !isfinite(cam->normalized_rect.width) ||
        !isfinite(cam->normalized_rect.height) ||
        cam->normalized_rect.width <= 0.0f ||
        cam->normalized_rect.height <= 0.0f ||
        cam->normalized_rect.x < 0.0f ||
        cam->normalized_rect.y < 0.0f ||
        cam->normalized_rect.x + cam->normalized_rect.width > 1.001f ||
        cam->normalized_rect.y + cam->normalized_rect.height > 1.001f)
        return 0;

    *manager_out = manager;
    *managed_camera_out = managed;
    *native_camera_out = native;
    return 1;
}

/* Unity Matrix4x4 storage is column-major; multiply matrix by column vector. */
static void matrix_vector(const float m[16], const float v[4], float out[4]) {
    for (unsigned row = 0; row < 4; ++row) {
        out[row] = m[row] * v[0] +
                   m[4u + row] * v[1] +
                   m[8u + row] * v[2] +
                   m[12u + row] * v[3];
    }
}

static int project_world(const CameraSnapshot *cam, Vec3 world,
                         float *screen_x, float *screen_y,
                         float *clip_w, int *inside) {
    float p[4] = {world.x, world.y, world.z, 1.0f};
    float view[4], clip[4];
    matrix_vector(cam->view, p, view);
    matrix_vector(cam->projection, view, clip);
    *clip_w = clip[3];

    if (!isfinite(clip[0]) || !isfinite(clip[1]) ||
        !isfinite(clip[2]) || !isfinite(clip[3]) ||
        clip[3] <= W_EPSILON) return 0;

    float ndc_x = clip[0] / clip[3];
    float ndc_y = clip[1] / clip[3];
    float rect_x = cam->normalized_rect.x * (float)cam->width;
    float rect_y = cam->normalized_rect.y * (float)cam->height;
    float rect_w = cam->normalized_rect.width * (float)cam->width;
    float rect_h = cam->normalized_rect.height * (float)cam->height;

    *screen_x = rect_x + (ndc_x + 1.0f) * 0.5f * rect_w;
    float screen_y_bottom = rect_y + (ndc_y + 1.0f) * 0.5f * rect_h;
    *screen_y = (float)cam->height - screen_y_bottom;

    if (!isfinite(*screen_x) || !isfinite(*screen_y)) return 0;
    *inside = (*screen_x >= rect_x &&
               *screen_x <= rect_x + rect_w &&
               *screen_y >= (float)cam->height - (rect_y + rect_h) &&
               *screen_y <= (float)cam->height - rect_y);
    return 1;
}

static uint64_t elapsed_ms(const struct timespec *start) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t sec = (int64_t)now.tv_sec - (int64_t)start->tv_sec;
    int64_t nsec = (int64_t)now.tv_nsec - (int64_t)start->tv_nsec;
    return (uint64_t)(sec * 1000 + nsec / 1000000);
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    g_pid = find_target_pid();
    if (g_pid <= 0) {
        puts("TARGET_PROCESS_NOT_FOUND,com.dts.freefireth");
        return 1;
    }
    g_fd = open(DEVICE, O_RDWR);
    if (g_fd < 0) {
        fprintf(stderr, "DEVICE_OPEN_FAILED,%s,%s\n", DEVICE, strerror(errno));
        return 1;
    }

    puts("TEST,PLAYER_WORLD_TO_SCREEN_PROBE");
    puts("MODE,READ_ONLY");
    puts("TARGET_PACKAGE,com.dts.freefireth");
    puts("TARGET_ABI,ARM32_ELF32");
    printf("PID,%d\n", g_pid);
    puts("POSITION_METHOD,CANDIDATE_A_TRANSFORM_HIERARCHY_COMPOSITION");
    puts("MATRIX_METHOD,VIEW_THEN_PROJECTION_COLUMN_MAJOR_COLUMN_VECTOR");
    puts("SCREEN_ORIGIN,TOP_LEFT");
    puts("NO_UNITY_CALLS,NO_WRITES,NO_HOOKS,NO_PATCHES");

    uintptr_t il2cpp_base = 0, unity_base = 0;
    uint32_t match_game = 0, match_object = 0, local_player = 0;
    uint32_t entries = 0, count = 0, length = 0;
    if (!resolve_context(&match_game, &match_object, &local_player,
                         &entries, &count, &length,
                         &il2cpp_base, &unity_base)) {
        close(g_fd);
        return 1;
    }

    PlayerEntry players[MAX_PLAYERS];
    size_t player_count = enumerate_players(entries, length, local_player,
                                             players, MAX_PLAYERS);
    printf("PLAYERNETWORK_COUNT,%zu\n", player_count);
    puts("IDENTITY_RULE,LOCAL_POINTER_OR_UMA_LOCAL_FLAG");
    puts("TEAM_RULE,UMA_TEAMMATE_FLAG");
    puts("NOTE,NOT_TEAMMATE_IS_NOT_AUTOMATICALLY_PROVEN_ENEMY");
    puts("NOTE,WORLD_POSITION_IS_HIERARCHY_COMPOSITION_CANDIDATE_REQUIRING_RUNTIME_VALIDATION");
    if (!player_count) {
        puts("NO_PLAYERNETWORK_ENTRIES");
        close(g_fd);
        return 1;
    }

    for (size_t i = 0; i < player_count; ++i) {
        printf("ENTITY,index=%" PRIu32 ",object=0x%08" PRIx32
               ",identity=%s,local_flag=",
               players[i].dictionary_index, players[i].object,
               identity_label(&players[i]));
        if (players[i].local_flag_valid) printf("%u", players[i].local_flag);
        else printf("NA");
        printf(",teammate_flag=");
        if (players[i].teammate_flag_valid) printf("%u", players[i].teammate_flag);
        else printf("NA");
        putchar('\n');
    }

    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);
    unsigned complete_samples = 0;

    for (unsigned s = 1; s <= SAMPLE_COUNT; ++s) {
        CameraSnapshot cam;
        memset(&cam, 0, sizeof(cam));
        uint32_t manager = 0, managed_camera = 0, native_camera = 0;
        int camera_ok = read_camera_snapshot(unity_base, match_game, &cam,
                                              &manager, &managed_camera,
                                              &native_camera);
        printf("\nSAMPLE,%u\nELAPSED_MS,%" PRIu64 "\n", s, elapsed_ms(&start));
        printf("CAMERA_STATUS,%s\n", camera_ok ? "EXACT" : "FAILED");
        if (camera_ok) {
            printf("CAMERA_MANAGER,0x%08" PRIx32 "\n", manager);
            printf("MANAGED_CAMERA,0x%08" PRIx32 "\n", managed_camera);
            printf("NATIVE_CAMERA,0x%08" PRIx32 "\n", native_camera);
            printf("DISPLAY_SIZE,%u,%u\n", cam.width, cam.height);
            printf("NORMALIZED_RECT,%.7g,%.7g,%.7g,%.7g\n",
                   cam.normalized_rect.x, cam.normalized_rect.y,
                   cam.normalized_rect.width, cam.normalized_rect.height);
        }

        unsigned entity_complete = 0;
        for (size_t i = 0; i < player_count; ++i) {
            Vec3 local_pos = {0}, world_pos = {0};
            unsigned parent_depth = 0;
            int pos_ok = get_world_position(players[i].object, &local_pos,
                                            &world_pos, &parent_depth);
            printf("PLAYER,index=%" PRIu32 ",identity=%s,position_status=%s",
                   players[i].dictionary_index, identity_label(&players[i]),
                   pos_ok ? "COMPOSED_CANDIDATE" : "FAILED");
            if (pos_ok) {
                printf(",local_xyz=%.6f,%.6f,%.6f"
                       ",world_xyz=%.6f,%.6f,%.6f"
                       ",parent_depth=%u",
                       local_pos.x, local_pos.y, local_pos.z,
                       world_pos.x, world_pos.y, world_pos.z,
                       parent_depth);
            }
            if (pos_ok && camera_ok) {
                float sx = 0.0f, sy = 0.0f, clip_w = 0.0f;
                int inside = 0;
                int projected = project_world(&cam, world_pos,
                                              &sx, &sy, &clip_w, &inside);
                printf(",projection_status=%s",
                       projected ? "PROJECTED" :
                       (clip_w <= W_EPSILON ? "BEHIND_OR_NEAR_PLANE" : "INVALID"));
                printf(",clip_w=%.7g", clip_w);
                if (projected) {
                    printf(",screen_xy=%.3f,%.3f,inside_viewport=%s",
                           sx, sy, inside ? "YES" : "NO");
                    entity_complete++;
                }
            } else {
                printf(",projection_status=%s",
                       camera_ok ? "POSITION_UNAVAILABLE" : "CAMERA_UNAVAILABLE");
            }
            putchar('\n');
        }

        printf("PROJECTED_ENTITY_COUNT,%u\n", entity_complete);
        if (camera_ok) complete_samples++;
        if (s != SAMPLE_COUNT) usleep(SAMPLE_INTERVAL_US);
    }

    printf("\nCAMERA_SAMPLES_COMPLETE,%u\n", complete_samples);
    printf("CAMERA_SAMPLES_EXPECTED,%u\n", SAMPLE_COUNT);
    printf("TEST_STATUS,%s\n",
           complete_samples == SAMPLE_COUNT ? "COMPLETE" : "PARTIAL");
    puts("READ_ONLY_CONFIRMATION,NO_WRITES_NO_CALLS_NO_HOOKS_NO_PATCHES");
    close(g_fd);
    return complete_samples == SAMPLE_COUNT ? 0 : 1;
}
