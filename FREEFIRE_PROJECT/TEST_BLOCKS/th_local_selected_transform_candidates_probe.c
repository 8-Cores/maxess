/*
 * th_local_selected_transform_candidates_probe.c
 * Read-only runtime correlation for Free Fire TH ARM32.
 *
 * Purpose:
 *   Compare ShadowState samples with the cached Transform and inspect local
 *   component-pointer candidates observed in BGHMOOBGDFH's native branches.
 *   Candidate pointers are diagnostic only, not a proven method return value.
 *
 * IMPORTANT:
 *   - The cached Transform remains the baseline; local component candidates
 *     are read-only and do not prove which Transform BGHMOOBGDFH selected.
 *   - No Unity/game method is invoked from this diagnostic process.
 *   - Run only in ordinary grounded movement (not flight, parachute,
 *     catapult/mount, or other special Transform states).
 *   - This probe does not call game methods, write memory, hook, or patch.
 *
 * Build/run:
 *   clang -O2 -Wall -Wextra -std=c11 \
 *     "$HOME/th_local_selected_transform_candidates_probe.c" \
 *     -o "$HOME/th_local_selected_transform_candidates_probe" -lm
 *   su -c "$HOME/th_local_selected_transform_candidates_probe"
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

#define SAMPLE_COUNT 12u
#define SAMPLE_INTERVAL_US 250000u
#define MAX_PLAYERS 128u
#define CLASS_SCAN_LIMIT 10000u
#define TRANSFORM_RECORD_SIZE 0x30u
#define TRANSFORM_INDEX_LIMIT 8192u

/* Existing, validated GameFacade -> MatchGame resolution. */
#define GAMEFACADE_GOT_RVA       0x0A150120u
#define GAMEFACADE_TYPEINFO_RVA  0x0A3E7334u
#define CLASS_NAME_OFFSET        0x08u
#define CLASS_STATIC_FIELDS      0x5Cu
#define CURRENT_MATCH_GAME       0x04u
#define MATCH_OBJECT             0x50u
#define MATCH_LOCAL_PLAYER       0x94u
#define MATCH_REPLICATION_DICT   0x6Cu

/* Dictionary layout. */
#define DICT_ENTRIES  0x0Cu
#define DICT_COUNT    0x10u
#define ARRAY_LENGTH  0x0Cu
#define ARRAY_DATA    0x10u
#define ENTRY_STRIDE  0x10u
#define ENTRY_HASH    0x00u
#define ENTRY_VALUE   0x0Cu

/* Player / ShadowState / cached Transform. */
#define PLAYER_SHADOW_STATE       0x1DB8u
#define SHADOW_POSITION_A         0x1Cu
#define SHADOW_POSITION_B         0x28u
#define PLAYER_CACHED_TRANSFORM   0x38u
#define MANAGED_NATIVE_POINTER    0x08u

/* Unity native Transform hierarchy record. */
#define NATIVE_HIERARCHY_OFFSET   0x1Cu
#define NATIVE_INDEX_OFFSET       0x20u
#define HIERARCHY_MATRIX_OFFSET   0x18u
#define HIERARCHY_PARENT_OFFSET   0x1Cu

/* UMA flags are reported as relationship context only. */
#define PLAYER_AVATAR_MANAGER 0x544u
#define AVATAR_MANAGER_AVATAR 0xA8u
#define AVATAR_UMA_DATA       0x14u
#define UMA_IS_LOCAL_PLAYER   0x58u
#define UMA_IS_TEAMMATE       0x59u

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
    uint32_t dictionary_index;
    uint8_t is_local;
    uint8_t is_teammate;
    int flags_valid;
    int local_pointer_match;
} PlayerEntry;

typedef struct {
    float x, y, z;
} Vec3;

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
            ",requested=%zu,ret=%d,errno=%d\n",
            address, size, ret, saved_errno);
        return 0;
    }
    return 1;
}

static int read_u32(uintptr_t address, uint32_t *out) {
    *out = 0;
    return read_mem(address, out, sizeof(*out));
}

static int read_u8(uintptr_t address, uint8_t *out) {
    *out = 0;
    return read_mem(address, out, sizeof(*out));
}

static int read_remote_string(uint32_t address, char *out, size_t cap) {
    if (address < 0x10000u || address >= 0xF0000000u || cap < 2) return 0;
    for (size_t i = 0; i < cap - 1; ++i) {
        char ch = 0;
        if (!read_mem((uintptr_t)address + i, &ch, 1)) return 0;
        out[i] = ch;
        if (ch == '\0') return 1;
    }
    out[cap - 1] = '\0';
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

static int get_module_base(uintptr_t *base) {
    ModuleBase req;
    memset(&req, 0, sizeof(req));
    char module_name[] = "libil2cpp.so";
    req.pid = g_pid;
    req.name = module_name;

    errno = 0;
    int ret = ioctl(g_fd, OP_MODULE_BASE, &req);
    if (ret != 0 || req.base == 0) {
        fprintf(stderr, "MODULE_BASE_FAILED,ret=%d,errno=%d\n", ret, errno);
        return 0;
    }
    *base = req.base;
    printf("MODULE_BASE,0x%08" PRIxPTR "\n", *base);
    return 1;
}

static int resolve_context(uint32_t *match_game, uint32_t *match_object,
                           uint32_t *local_player, uint32_t *entries,
                           uint32_t *count, uint32_t *length) {
    uintptr_t module_base = 0;
    if (!get_module_base(&module_base)) return 0;

    uint64_t got_slot = (uint64_t)module_base + GAMEFACADE_GOT_RVA;
    uint64_t expected_cell = (uint64_t)module_base + GAMEFACADE_TYPEINFO_RVA;
    uint32_t got_value = 0, facade_class = 0, static_fields = 0;
    uint32_t dictionary = 0;

    if (got_slot > UINT32_MAX || expected_cell > UINT32_MAX ||
        !read_u32((uintptr_t)got_slot, &got_value) ||
        got_value != (uint32_t)expected_cell) {
        fprintf(stderr, "GAMEFACADE_TYPEINFO_CELL_MISMATCH\n");
        return 0;
    }

    if (!read_u32(got_value, &facade_class) || !ptr_ok(facade_class) ||
        !read_u32((uintptr_t)facade_class + CLASS_STATIC_FIELDS,
                  &static_fields) || !ptr_ok(static_fields)) {
        fprintf(stderr, "FACADE_CLASS_OR_STATICS_INVALID\n");
        return 0;
    }

    if (!read_u32((uintptr_t)static_fields + CURRENT_MATCH_GAME,
                  match_game) || !ptr_ok(*match_game)) {
        fprintf(stderr, "CURRENT_MATCH_GAME_INVALID\n");
        return 0;
    }

    if (!read_u32((uintptr_t)*match_game + MATCH_OBJECT, match_object) ||
        !ptr_ok(*match_object) ||
        !read_u32((uintptr_t)*match_object + MATCH_LOCAL_PLAYER,
                  local_player)) {
        fprintf(stderr, "MATCH_OBJECT_OR_LOCAL_POINTER_READ_FAILED\n");
        return 0;
    }

    if (!read_u32((uintptr_t)*match_game + MATCH_REPLICATION_DICT,
                  &dictionary) || !ptr_ok(dictionary) ||
        !read_u32((uintptr_t)dictionary + DICT_ENTRIES, entries) ||
        !ptr_ok(*entries) ||
        !read_u32((uintptr_t)dictionary + DICT_COUNT, count) ||
        !read_u32((uintptr_t)*entries + ARRAY_LENGTH, length) ||
        *count > CLASS_SCAN_LIMIT || *length > CLASS_SCAN_LIMIT ||
        *count > *length) {
        fprintf(stderr, "REPLICATION_DICTIONARY_INVALID\n");
        return 0;
    }

    printf("MATCH_GAME,0x%08" PRIx32 "\n", *match_game);
    printf("MATCH_OBJECT,0x%08" PRIx32 "\n", *match_object);
    printf("LOCAL_PLAYER_POINTER,0x%08" PRIx32 "\n", *local_player);
    printf("REPLICATION_DICTIONARY,0x%08" PRIx32 "\n", dictionary);
    printf("DICTIONARY_COUNT,%" PRIu32 "\n", *count);
    printf("DICTIONARY_ARRAY_LENGTH,%" PRIu32 "\n", *length);
    return 1;
}

static int read_uma_flags(uint32_t player, uint8_t *is_local,
                          uint8_t *is_teammate) {
    uint32_t manager = 0, avatar = 0, uma = 0;
    if (!read_u32((uintptr_t)player + PLAYER_AVATAR_MANAGER, &manager) ||
        !ptr_ok(manager) ||
        !read_u32((uintptr_t)manager + AVATAR_MANAGER_AVATAR, &avatar) ||
        !ptr_ok(avatar) ||
        !read_u32((uintptr_t)avatar + AVATAR_UMA_DATA, &uma) ||
        !ptr_ok(uma) ||
        !read_u8((uintptr_t)uma + UMA_IS_LOCAL_PLAYER, is_local) ||
        !read_u8((uintptr_t)uma + UMA_IS_TEAMMATE, is_teammate))
        return 0;
    return 1;
}

static size_t enumerate_players(uint32_t entries, uint32_t length,
                                uint32_t local_player, PlayerEntry *out,
                                size_t capacity) {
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
            strcmp(class_name, "PlayerNetwork") != 0)
            continue;

        if (found >= capacity) {
            fprintf(stderr, "PLAYER_CAPACITY_REACHED,%zu\n", capacity);
            break;
        }

        PlayerEntry *p = &out[found++];
        memset(p, 0, sizeof(*p));
        p->object = object;
        p->dictionary_index = i;
        p->local_pointer_match = local_player != 0 && object == local_player;
        p->flags_valid = read_uma_flags(object, &p->is_local,
                                        &p->is_teammate);
    }
    return found;
}

static const char *relation(const PlayerEntry *p) {
    if (p->local_pointer_match) return "LOCAL_POINTER_MATCH";
    if (!p->flags_valid) return "FLAGS_UNAVAILABLE";
    if (p->is_local) return "LOCAL_FLAG";
    if (p->is_teammate) return "TEAMMATE_FLAG";
    return "NOT_TEAMMATE_ONLY";
}

static int read_vec3(uintptr_t address, Vec3 *v) {
    float values[3] = {0};
    if (!read_mem(address, values, sizeof(values))) return 0;
    v->x = values[0];
    v->y = values[1];
    v->z = values[2];
    return isfinite(v->x) && isfinite(v->y) && isfinite(v->z);
}

static double distance3(Vec3 a, Vec3 b) {
    double x = (double)a.x - b.x;
    double y = (double)a.y - b.y;
    double z = (double)a.z - b.z;
    return sqrt(x*x + y*y + z*z);
}

static int read_candidate_transform(uint32_t player, Vec3 *position,
                                    int32_t *parent_index,
                                    uint32_t *managed_out,
                                    uint32_t *native_out,
                                    uint32_t *hierarchy_out) {
    uint32_t managed = 0, native = 0, hierarchy = 0, index = 0;
    uint32_t matrix = 0, parents = 0;

    if (!read_u32((uintptr_t)player + PLAYER_CACHED_TRANSFORM, &managed) ||
        !ptr_ok(managed) ||
        !read_u32((uintptr_t)managed + MANAGED_NATIVE_POINTER, &native) ||
        !ptr_ok(native) ||
        !read_u32((uintptr_t)native + NATIVE_HIERARCHY_OFFSET, &hierarchy) ||
        !ptr_ok(hierarchy) ||
        !read_u32((uintptr_t)native + NATIVE_INDEX_OFFSET, &index) ||
        index >= TRANSFORM_INDEX_LIMIT ||
        !read_u32((uintptr_t)hierarchy + HIERARCHY_MATRIX_OFFSET, &matrix) ||
        !ptr_ok(matrix) ||
        !read_u32((uintptr_t)hierarchy + HIERARCHY_PARENT_OFFSET, &parents) ||
        !ptr_ok(parents))
        return 0;

    uint64_t record = (uint64_t)matrix +
                      (uint64_t)index * TRANSFORM_RECORD_SIZE;
    uint64_t parent = (uint64_t)parents + (uint64_t)index * 4u;
    if (record > UINT32_MAX || parent > UINT32_MAX ||
        !read_vec3((uintptr_t)record, position))
        return 0;

    uint32_t parent_raw = 0;
    if (!read_u32((uintptr_t)parent, &parent_raw)) return 0;

    *parent_index = (int32_t)parent_raw;
    *managed_out = managed;
    *native_out = native;
    *hierarchy_out = hierarchy;
    return 1;
}

 
/* BGHMOOBGDFH caller-side state-specific Transform candidates.
 * These are read-only pointer candidates observed in its ARM32 control flow.
 * They are NOT asserted to be the selected Transform without executing the
 * managed method on Unity's owning thread.
 */
#define PLAYER_SPECIAL_SLOT_8E0 0x8E0u
#define PLAYER_SPECIAL_SLOT_8FC 0x8FCu
#define PLAYER_SPECIAL_SLOT_134C 0x134Cu
#define PLAYER_SPECIAL_SLOT_1A68 0x1A68u
#define COMPONENT_TRANSFORM_CANDIDATE 0x24u

static void report_correlation(Vec3 a, Vec3 b, Vec3 transform);

static int read_transform_object(uint32_t managed, Vec3 *position,
                                 int32_t *parent_index,
                                 uint32_t *native_out,
                                 uint32_t *hierarchy_out) {
    uint32_t native = 0, hierarchy = 0, index = 0, matrix = 0, parents = 0;
    if (!ptr_ok(managed) ||
        !read_u32((uintptr_t)managed + MANAGED_NATIVE_POINTER, &native) ||
        !ptr_ok(native) ||
        !read_u32((uintptr_t)native + NATIVE_HIERARCHY_OFFSET, &hierarchy) ||
        !ptr_ok(hierarchy) ||
        !read_u32((uintptr_t)native + NATIVE_INDEX_OFFSET, &index) ||
        index >= TRANSFORM_INDEX_LIMIT ||
        !read_u32((uintptr_t)hierarchy + HIERARCHY_MATRIX_OFFSET, &matrix) ||
        !ptr_ok(matrix) ||
        !read_u32((uintptr_t)hierarchy + HIERARCHY_PARENT_OFFSET, &parents) ||
        !ptr_ok(parents)) return 0;

    uint64_t record=(uint64_t)matrix+(uint64_t)index*TRANSFORM_RECORD_SIZE;
    uint64_t parent=(uint64_t)parents+(uint64_t)index*4u;
    uint32_t parent_raw=0;
    if(record>UINT32_MAX || parent>UINT32_MAX ||
       !read_vec3((uintptr_t)record,position) ||
       !read_u32((uintptr_t)parent,&parent_raw)) return 0;
    *parent_index=(int32_t)parent_raw;
    *native_out=native;
    *hierarchy_out=hierarchy;
    return 1;
}

static void emit_transform_candidate(const char *label, uint32_t component,
                                     uint32_t managed, Vec3 a, Vec3 b) {
    Vec3 t={0};
    int32_t parent=INT32_MIN;
    uint32_t native=0,hierarchy=0;
    if(!read_transform_object(managed,&t,&parent,&native,&hierarchy)) {
        printf("LOCAL_TRANSFORM_CANDIDATE,label=%s,component=0x%08" PRIx32
               ",managed=0x%08" PRIx32 ",STATUS=NOT_A_READABLE_TRANSFORM\n",
               label,component,managed);
        return;
    }
    printf("LOCAL_TRANSFORM_CANDIDATE,label=%s,component=0x%08" PRIx32
           ",managed=0x%08" PRIx32 ",native=0x%08" PRIx32
           ",hierarchy=0x%08" PRIx32 ",parent_index=%" PRId32 ",",
           label,component,managed,native,hierarchy,parent);
    report_correlation(a,b,t);
}

static void inspect_component_slot(uint32_t player, uint32_t offset,
                                    const char *label, Vec3 a, Vec3 b) {
    uint32_t component=0, nested=0;
    if(!read_u32((uintptr_t)player+offset,&component) || !ptr_ok(component)) {
        printf("LOCAL_COMPONENT_SLOT,label=%s,offset=0x%X,STATUS=NULL_OR_INVALID\n",
               label,offset);
        return;
    }
    emit_transform_candidate(label,component,component,a,b);
    if(read_u32((uintptr_t)component+COMPONENT_TRANSFORM_CANDIDATE,&nested) &&
       ptr_ok(nested)) {
        char nested_label[64];
        snprintf(nested_label,sizeof(nested_label),"%s_PLUS_24",label);
        emit_transform_candidate(nested_label,component,nested,a,b);
    } else {
        printf("LOCAL_COMPONENT_NESTED,label=%s,offset=+0x24,STATUS=INVALID\n",
               label);
    }
}

static void inspect_local_transform_candidates(uint32_t player,
                                                Vec3 a, Vec3 b) {
    inspect_component_slot(player,PLAYER_SPECIAL_SLOT_8E0,"PLAYER_PLUS_8E0",a,b);
    inspect_component_slot(player,PLAYER_SPECIAL_SLOT_8FC,"PLAYER_PLUS_8FC",a,b);
    inspect_component_slot(player,PLAYER_SPECIAL_SLOT_134C,"PLAYER_PLUS_134C",a,b);
    inspect_component_slot(player,PLAYER_SPECIAL_SLOT_1A68,"PLAYER_PLUS_1A68",a,b);
}

static void report_correlation(Vec3 a, Vec3 b, Vec3 transform) {
    double dx = (double)b.x - a.x;
    double dy = (double)b.y - a.y;
    double dz = (double)b.z - a.z;
    double denom = dx*dx + dy*dy + dz*dz;
    double alpha = -1.0;
    double residual = -1.0;
    double clamped_residual = -1.0;

    if (denom > 1e-10) {
        double tx = (double)transform.x - a.x;
        double ty = (double)transform.y - a.y;
        double tz = (double)transform.z - a.z;
        alpha = (tx*dx + ty*dy + tz*dz) / denom;

        double px = (double)a.x + alpha*dx;
        double py = (double)a.y + alpha*dy;
        double pz = (double)a.z + alpha*dz;
        double ex = (double)transform.x - px;
        double ey = (double)transform.y - py;
        double ez = (double)transform.z - pz;
        residual = sqrt(ex*ex + ey*ey + ez*ez);

        double ac = alpha;
        if (ac < 0.0) ac = 0.0;
        if (ac > 1.0) ac = 1.0;
        px = (double)a.x + ac*dx;
        py = (double)a.y + ac*dy;
        pz = (double)a.z + ac*dz;
        ex = (double)transform.x - px;
        ey = (double)transform.y - py;
        ez = (double)transform.z - pz;
        clamped_residual = sqrt(ex*ex + ey*ey + ez*ez);
    }

    printf("A,%.6f,%.6f,%.6f,"
           "B,%.6f,%.6f,%.6f,"
           "T,%.6f,%.6f,%.6f,"
           "SEGMENT_ALPHA,%.6f,RESIDUAL,%.6f,"
           "CLAMPED_RESIDUAL,%.6f,DIST_T_A,%.6f,DIST_T_B,%.6f\n",
           a.x, a.y, a.z, b.x, b.y, b.z,
           transform.x, transform.y, transform.z,
           alpha, residual, clamped_residual,
           distance3(transform, a), distance3(transform, b));
}

int main(void) {
    g_pid = find_target_pid();
    if (g_pid <= 0) {
        fprintf(stderr, "TARGET_PROCESS_NOT_FOUND,com.dts.freefireth\n");
        return 1;
    }

    g_fd = open(DEVICE, O_RDWR);
    if (g_fd < 0) {
        fprintf(stderr, "DRIVER_OPEN_FAILED,%s,errno=%d\n",
                DEVICE, errno);
        return 1;
    }

    uint32_t match_game = 0, match_object = 0, local_player = 0;
    uint32_t entries = 0, count = 0, length = 0;

    printf("TEST,TH_LOCAL_SELECTED_TRANSFORM_CANDIDATES\n");
    printf("MODE,READ_ONLY_NO_ENGINE_CALLS\n");
    printf("TARGET_PACKAGE,com.dts.freefireth\n");
    printf("TARGET_ABI,ARM32_ELF32\n");
    printf("PID,%d\n", g_pid);
    printf("SHADOW_STATE_FIELD,+0x1DB8\n");
    printf("SHADOW_POSITION_A,+0x1C_VECTOR3\n");
    printf("SHADOW_POSITION_B,+0x28_VECTOR3\n");
    printf("CACHED_TRANSFORM_FIELD,+0x38\n");
    printf("TRANSFORM_RECORD,0x30_BYTES_CANDIDATE_A_FIRST_THREE_FLOATS\n");
    printf("SPECIAL_STATES,EXCLUDE_FLIGHT_PARACHUTE_CATAPULT_MOUNT\n");
    printf("NOTE,NOT_TEAMMATE_ONLY_IS_NOT_PROOF_OF_ENEMY_IDENTITY\n");

    if (!resolve_context(&match_game, &match_object, &local_player,
                         &entries, &count, &length)) {
        close(g_fd);
        return 1;
    }

    PlayerEntry players[MAX_PLAYERS];
    size_t player_count = enumerate_players(entries, length, local_player,
                                             players, MAX_PLAYERS);
    printf("PLAYERNETWORK_COUNT,%zu\n", player_count);
    printf("SAMPLE_COUNT,%u\n", SAMPLE_COUNT);
    printf("SAMPLE_INTERVAL_MS,250\n");

    if (!player_count) {
        fprintf(stderr, "NO_PLAYERNETWORK_OBJECTS\n");
        close(g_fd);
        return 1;
    }

    for (size_t i = 0; i < player_count; ++i) {
        printf("ENTITY,index=%" PRIu32 ",object=0x%08" PRIx32
               ",relation=%s,local_ptr_match=%d,uma_local=",
               players[i].dictionary_index, players[i].object,
               relation(&players[i]), players[i].local_pointer_match);
        if (players[i].flags_valid) printf("%u", players[i].is_local);
        else printf("NA");
        printf(",uma_teammate=");
        if (players[i].flags_valid) printf("%u", players[i].is_teammate);
        else printf("NA");
        printf("\n");
    }

    unsigned complete = 0, root_records = 0, shadow_reads = 0;
    for (unsigned sample = 1; sample <= SAMPLE_COUNT; ++sample) {
        printf("\nSAMPLE,%u\n", sample);
        for (size_t i = 0; i < player_count; ++i) {
            const PlayerEntry *p = &players[i];
            uint32_t shadow = 0, managed = 0, native = 0, hierarchy = 0;
            Vec3 a = {0}, b = {0}, transform = {0};
            int32_t parent_index = INT32_MIN;

            if (!read_u32((uintptr_t)p->object + PLAYER_SHADOW_STATE,
                          &shadow) || !ptr_ok(shadow)) {
                printf("ENTITY_SAMPLE,index=%" PRIu32
                       ",STATUS=SHADOW_STATE_INVALID\n",
                       p->dictionary_index);
                continue;
            }

            if (!read_vec3((uintptr_t)shadow + SHADOW_POSITION_A, &a) ||
                !read_vec3((uintptr_t)shadow + SHADOW_POSITION_B, &b)) {
                printf("ENTITY_SAMPLE,index=%" PRIu32
                       ",shadow=0x%08" PRIx32
                       ",STATUS=SHADOW_VECTOR_READ_FAILED\n",
                       p->dictionary_index, shadow);
                continue;
            }
            shadow_reads++;

            if (!read_candidate_transform(p->object, &transform,
                                          &parent_index, &managed, &native,
                                          &hierarchy)) {
                printf("ENTITY_SAMPLE,index=%" PRIu32
                       ",shadow=0x%08" PRIx32
                       ",STATUS=TRANSFORM_RECORD_READ_FAILED\n",
                       p->dictionary_index, shadow);
                continue;
            }

            printf("ENTITY_SAMPLE,index=%" PRIu32
                   ",object=0x%08" PRIx32
                   ",shadow=0x%08" PRIx32
                   ",managed=0x%08" PRIx32
                   ",native=0x%08" PRIx32
                   ",hierarchy=0x%08" PRIx32
                   ",parent_index=%" PRId32 ",",
                   p->dictionary_index, p->object, shadow,
                   managed, native, hierarchy, parent_index);

            if (p->local_pointer_match) {
                printf("LOCAL_SELECTED_TRANSFORM_CANDIDATES_BEGIN,index=%" PRIu32 "\n",
                       p->dictionary_index);
                inspect_local_transform_candidates(p->object,a,b);
                printf("LOCAL_SELECTED_TRANSFORM_CANDIDATES_END\n");
            }

            if (parent_index == -1) {
                printf("RECORD_KIND,ROOT_CANDIDATE,");
                report_correlation(a, b, transform);
                root_records++;
            } else {
                printf("RECORD_KIND,NON_ROOT_OR_UNKNOWN,"
                       "A,%.6f,%.6f,%.6f,"
                       "B,%.6f,%.6f,%.6f,"
                       "T,%.6f,%.6f,%.6f,"
                       "CORRELATION,NOT_COMPUTED\n",
                       a.x, a.y, a.z, b.x, b.y, b.z,
                       transform.x, transform.y, transform.z);
            }
            complete++;
        }
        if (sample != SAMPLE_COUNT) usleep(SAMPLE_INTERVAL_US);
    }

    printf("\nSUMMARY,ENTITY_SAMPLES_COMPLETE,%u\n", complete);
    printf("SUMMARY,SHADOW_VECTOR_PAIRS_READ,%u\n", shadow_reads);
    printf("SUMMARY,ROOT_RECORD_SAMPLES,%u\n", root_records);
    printf("SUMMARY,ENTITY_SAMPLES_EXPECTED,%zu\n",
           player_count * (size_t)SAMPLE_COUNT);
    printf("TEST_STATUS,%s\n",
           complete == player_count * SAMPLE_COUNT
               ? "READ_ONLY_COMPLETE" : "READ_ONLY_PARTIAL");
    printf("INTERPRETATION,LOW_RESIDUAL_AND_ALPHA_IN_0_TO_1_SUPPORTS"
           "_NUMERIC_CORRESPONDENCE_ONLY\n");
    printf("LIMIT,NO_DIRECT_TRACE_OF_KIIBFPECEFO_CALL_OR_RENDER_RATIO\n");
    printf("LIMIT,CACHED_TRANSFORM_IS_NOT_RUNTIME_PROOF_OF_SPECIAL_STATE"
           "_SELECTED_TRANSFORM\n");

    close(g_fd);
    return 0;
}
