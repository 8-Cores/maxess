/*
 * transform_motion_correlation_probe.c
 * Read-only all-PlayerNetwork identity + Transform survey for Free Fire TH ARM32.
 *
 * Usage:
 *   su -c "$HOME/transform_motion_correlation_probe stationary"
 *   su -c "$HOME/transform_motion_correlation_probe moving"
 *
 * Unlike the previous first-valid-object sampler, this version enumerates
 * every PlayerNetwork in MatchGame.m_ReplicationEntitis and reports:
 *   - local pointer identity (MatchGame.m_Match + 0x94)
 *   - UMAData.isLocalPlayer (+0x58)
 *   - UMAData.isTeammate (+0x59)
 *   - Candidate-A Transform chain and raw 0x30 record
 *
 * It never guesses an entity from dictionary order and assigns no semantics
 * to raw transform words. All reads are read-only.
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
#include <time.h>
#include <unistd.h>

#define DEVICE "/dev/phmeop"
#define OP_READ_MEM 0x801
#define OP_MODULE_BASE 0x803

#define SAMPLE_COUNT 8
#define SAMPLE_INTERVAL_US 1000000
#define RECORD_SIZE 0x30u
#define MAX_PLAYERS 128u
#define CLASS_SCAN_LIMIT 10000u

/* GameFacade -> MatchGame -> MatchObject/local player and entity dictionary. */
#define GAMEFACADE_GOT_RVA       0x0A150120u
#define GAMEFACADE_TYPEINFO_RVA  0x0A3E7334u
#define CLASS_NAME_OFFSET       0x08u
#define CLASS_STATIC_FIELDS     0x5Cu
#define CURRENT_MATCH_GAME      0x04u
#define MATCH_OBJECT            0x50u
#define MATCH_LOCAL_PLAYER      0x94u
#define MATCH_REPLICATION_DICT  0x6Cu

/* Dictionary layout used by the existing validated registry traversal. */
#define DICT_ENTRIES  0x0Cu
#define DICT_COUNT    0x10u
#define ARRAY_LENGTH  0x0Cu
#define ARRAY_DATA    0x10u
#define ENTRY_STRIDE  0x10u
#define ENTRY_HASH    0x00u
#define ENTRY_VALUE   0x0Cu

/* Player -> AvatarManager -> IUmaAvatar -> UMAData. */
#define PLAYER_AVATAR_MANAGER 0x544u
#define AVATAR_MANAGER_AVATAR 0xA8u
#define AVATAR_UMA_DATA       0x14u
#define UMA_IS_LOCAL_PLAYER   0x58u
#define UMA_IS_TEAMMATE       0x59u

/* Candidate-A Transform chain. */
#define PLAYER_TRANSFORM_OFFSET 0x38u
#define MANAGED_NATIVE_OFFSET   0x08u
#define NATIVE_HIERARCHY_OFFSET 0x1Cu
#define NATIVE_INDEX_OFFSET     0x20u
#define HIERARCHY_MATRIX_OFFSET 0x18u
#define HIERARCHY_PARENT_OFFSET 0x1Cu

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
    uint8_t local_flag;
    uint8_t teammate_flag;
    int local_flag_valid;
    int teammate_flag_valid;
    int local_pointer_match;
    int avatar_chain_valid;
} PlayerEntry;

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
    if (ret != (int)size) {
        fprintf(stderr,
            "READ_FAIL,address=0x%08" PRIxPTR
            ",requested=%zu,ret=%d,errno=%d\n",
            address, size, ret, errno);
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

static int resolve_match_context(uint32_t *match_game,
                                 uint32_t *match_object,
                                 uint32_t *local_player,
                                 uint32_t *dictionary,
                                 uint32_t *entries,
                                 uint32_t *count,
                                 uint32_t *length) {
    uintptr_t module_base = 0;
    if (!get_module_base(&module_base)) return 0;

    uint64_t got_slot = (uint64_t)module_base + GAMEFACADE_GOT_RVA;
    uint64_t expected_cell = (uint64_t)module_base + GAMEFACADE_TYPEINFO_RVA;
    uint32_t got_value = 0, facade_class = 0, static_fields = 0;

    if (got_slot > UINT32_MAX || expected_cell > UINT32_MAX ||
        !read_u32((uintptr_t)got_slot, &got_value) ||
        got_value != (uint32_t)expected_cell) {
        fprintf(stderr, "GAMEFACADE_TYPEINFO_CELL_MISMATCH_OR_READ_FAILURE\n");
        return 0;
    }

    if (!read_u32(got_value, &facade_class) || !ptr_ok(facade_class) ||
        !read_u32((uintptr_t)facade_class + CLASS_STATIC_FIELDS, &static_fields) ||
        !ptr_ok(static_fields)) {
        fprintf(stderr, "GAMEFACADE_CLASS_OR_STATIC_FIELDS_INVALID\n");
        return 0;
    }

    if (!read_u32((uintptr_t)static_fields + CURRENT_MATCH_GAME, match_game) ||
        !ptr_ok(*match_game)) {
        fprintf(stderr, "CURRENT_MATCH_GAME_INVALID\n");
        return 0;
    }

    if (!read_u32((uintptr_t)*match_game + MATCH_OBJECT, match_object) ||
        !ptr_ok(*match_object)) {
        fprintf(stderr, "MATCH_OBJECT_INVALID\n");
        return 0;
    }

    /* A null local pointer is allowed; UMAData.isLocalPlayer remains a second identity source. */
    if (!read_u32((uintptr_t)*match_object + MATCH_LOCAL_PLAYER, local_player)) {
        fprintf(stderr, "LOCAL_PLAYER_POINTER_READ_FAILED\n");
        return 0;
    }

    if (!read_u32((uintptr_t)*match_game + MATCH_REPLICATION_DICT, dictionary) ||
        !ptr_ok(*dictionary) ||
        !read_u32((uintptr_t)*dictionary + DICT_ENTRIES, entries) ||
        !ptr_ok(*entries) ||
        !read_u32((uintptr_t)*dictionary + DICT_COUNT, count) ||
        !read_u32((uintptr_t)*entries + ARRAY_LENGTH, length) ||
        *count > CLASS_SCAN_LIMIT || *length > CLASS_SCAN_LIMIT ||
        *count > *length) {
        fprintf(stderr, "REPLICATION_DICTIONARY_HEADER_INVALID\n");
        return 0;
    }

    printf("MATCH_GAME,0x%08" PRIx32 "\n", *match_game);
    printf("MATCH_OBJECT,0x%08" PRIx32 "\n", *match_object);
    printf("LOCAL_PLAYER_POINTER,0x%08" PRIx32 "\n", *local_player);
    printf("REPLICATION_DICTIONARY,0x%08" PRIx32 "\n", *dictionary);
    printf("DICTIONARY_COUNT,%" PRIu32 "\n", *count);
    printf("DICTIONARY_ARRAY_LENGTH,%" PRIu32 "\n", *length);
    return 1;
}

static int resolve_uma_flags(uint32_t player, uint8_t *is_local,
                             uint8_t *is_teammate) {
    uint32_t avatar_manager = 0, avatar = 0, uma_data = 0;

    if (!read_u32((uintptr_t)player + PLAYER_AVATAR_MANAGER, &avatar_manager) ||
        !ptr_ok(avatar_manager) ||
        !read_u32((uintptr_t)avatar_manager + AVATAR_MANAGER_AVATAR, &avatar) ||
        !ptr_ok(avatar) ||
        !read_u32((uintptr_t)avatar + AVATAR_UMA_DATA, &uma_data) ||
        !ptr_ok(uma_data))
        return 0;

    if (!read_u8((uintptr_t)uma_data + UMA_IS_LOCAL_PLAYER, is_local) ||
        !read_u8((uintptr_t)uma_data + UMA_IS_TEAMMATE, is_teammate))
        return 0;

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
            strcmp(class_name, "PlayerNetwork") != 0)
            continue;

        if (found >= capacity) {
            fprintf(stderr, "PLAYER_CAPACITY_REACHED,%zu\n", capacity);
            break;
        }

        PlayerEntry *p = &players[found];
        memset(p, 0, sizeof(*p));
        p->object = object;
        p->dictionary_index = i;
        p->local_pointer_match = (local_player != 0 && object == local_player);

        uint8_t local_value = 0, teammate_value = 0;
        if (resolve_uma_flags(object, &local_value, &teammate_value)) {
            p->avatar_chain_valid = 1;
            p->local_flag = local_value;
            p->teammate_flag = teammate_value;
            p->local_flag_valid = 1;
            p->teammate_flag_valid = 1;
        }

        ++found;
    }

    return found;
}

static const char *identity_label(const PlayerEntry *p) {
    if (p->local_pointer_match && p->local_flag_valid && p->local_flag == 0)
        return "IDENTITY_CONFLICT";
    if (p->local_pointer_match || (p->local_flag_valid && p->local_flag == 1))
        return "LOCAL";
    if (p->local_flag_valid && p->local_flag == 0 &&
        p->teammate_flag_valid && p->teammate_flag == 1)
        return "TEAMMATE";
    if (p->local_flag_valid && p->local_flag == 0 &&
        p->teammate_flag_valid && p->teammate_flag == 0)
        return "NOT_TEAMMATE";
    return "UNKNOWN";
}

static uint64_t elapsed_ms(const struct timespec *start) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t sec = (int64_t)now.tv_sec - (int64_t)start->tv_sec;
    int64_t nsec = (int64_t)now.tv_nsec - (int64_t)start->tv_nsec;
    return (uint64_t)(sec * 1000 + nsec / 1000000);
}

static void print_hex(const unsigned char *data, size_t size) {
    for (size_t i = 0; i < size; ++i)
        printf("%02X%s", data[i], (i + 1 == size) ? "" : " ");
}

static int sample_player(const PlayerEntry *p) {
    uint32_t managed = 0, native = 0, hierarchy = 0, index = 0;
    uint32_t matrix_base = 0, parent_base = 0, parent_index = 0;

    printf("PLAYER,index=%" PRIu32 ",object=0x%08" PRIx32
           ",identity=%s,local_ptr_match=%d,local_flag=",
           p->dictionary_index, p->object, identity_label(p),
           p->local_pointer_match);

    if (p->local_flag_valid) printf("%u", p->local_flag);
    else printf("NA");

    printf(",teammate_flag=");
    if (p->teammate_flag_valid) printf("%u", p->teammate_flag);
    else printf("NA");

    if (!read_u32((uintptr_t)p->object + PLAYER_TRANSFORM_OFFSET, &managed) ||
        !ptr_ok(managed)) {
        printf(",TRANSFORM_STATUS=MANAGED_INVALID\n");
        return 0;
    }
    if (!read_u32((uintptr_t)managed + MANAGED_NATIVE_OFFSET, &native) ||
        !ptr_ok(native)) {
        printf(",TRANSFORM_STATUS=NATIVE_INVALID\n");
        return 0;
    }
    if (!read_u32((uintptr_t)native + NATIVE_HIERARCHY_OFFSET, &hierarchy) ||
        !ptr_ok(hierarchy)) {
        printf(",TRANSFORM_STATUS=HIERARCHY_INVALID\n");
        return 0;
    }
    if (!read_u32((uintptr_t)native + NATIVE_INDEX_OFFSET, &index) ||
        !read_u32((uintptr_t)hierarchy + HIERARCHY_MATRIX_OFFSET, &matrix_base) ||
        !ptr_ok(matrix_base) ||
        !read_u32((uintptr_t)hierarchy + HIERARCHY_PARENT_OFFSET, &parent_base) ||
        !ptr_ok(parent_base)) {
        printf(",TRANSFORM_STATUS=LAYOUT_READ_FAILED\n");
        return 0;
    }

    uint64_t record_address = (uint64_t)matrix_base +
                              (uint64_t)index * RECORD_SIZE;
    uint64_t parent_address = (uint64_t)parent_base +
                              (uint64_t)index * sizeof(uint32_t);
    if (record_address > UINT32_MAX || parent_address > UINT32_MAX) {
        printf(",TRANSFORM_STATUS=ADDRESS_OVERFLOW\n");
        return 0;
    }

    unsigned char record[RECORD_SIZE];
    if (!read_mem((uintptr_t)record_address, record, sizeof(record)) ||
        !read_u32((uintptr_t)parent_address, &parent_index)) {
        printf(",TRANSFORM_STATUS=RECORD_OR_PARENT_READ_FAILED\n");
        return 0;
    }

    printf(",TRANSFORM_STATUS=EXACT"
           ",managed=0x%08" PRIx32
           ",native=0x%08" PRIx32
           ",hierarchy=0x%08" PRIx32
           ",transform_index=%" PRIu32
           ",record_address=0x%08" PRIx64
           ",parent_index=%" PRId32
           ",raw_0x30=",
           managed, native, hierarchy, index, record_address,
           (int32_t)parent_index);
    print_hex(record, sizeof(record));
    printf("\n");
    return 1;
}

int main(int argc, char **argv) {
    if (argc != 2 ||
        (strcmp(argv[1], "stationary") != 0 &&
         strcmp(argv[1], "moving") != 0)) {
        fprintf(stderr, "Usage: %s stationary|moving\n", argv[0]);
        return 2;
    }

    const char *phase = argv[1];
    g_pid = find_target_pid();
    if (g_pid <= 0) {
        fprintf(stderr, "Target process com.dts.freefireth not found.\n");
        return 1;
    }

    g_fd = open(DEVICE, O_RDWR);
    if (g_fd < 0) {
        fprintf(stderr, "Cannot open %s: %s\n", DEVICE, strerror(errno));
        return 1;
    }

    uint32_t match_game = 0, match_object = 0, local_player = 0;
    uint32_t dictionary = 0, entries = 0, count = 0, length = 0;

    printf("TEST,TRANSFORM_MOTION_CORRELATION_PROBE\n");
    printf("MODE,READ_ONLY\n");
    printf("TARGET_PACKAGE,com.dts.freefireth\n");
    printf("TARGET_ABI,ARM32_ELF32\n");
    printf("PID,%d\n", g_pid);
    printf("PHASE,%s\n", phase);

    if (!resolve_match_context(&match_game, &match_object, &local_player,
                               &dictionary, &entries, &count, &length)) {
        close(g_fd);
        return 1;
    }

    PlayerEntry players[MAX_PLAYERS];
    size_t player_count = enumerate_players(entries, length, local_player,
                                            players, MAX_PLAYERS);

    printf("PLAYERNETWORK_COUNT,%zu\n", player_count);
    printf("IDENTITY_RULE,LOCAL_POINTER_MATCH_OR_UMA_LOCAL_FLAG\n");
    printf("TEAM_RULE,UMA_TEAMMATE_FLAG_ONLY\n");
    printf("NOTE,NOT_TEAMMATE_IS_NOT_AUTOMATICALLY_PROVEN_ENEMY\n");
    printf("SAMPLE_COUNT,%d\nINTERVAL_MS,1000\n", SAMPLE_COUNT);
    printf("NOTE_RAW,RAW_0x30_BYTES_ONLY_NO_POSITION_FIELD_SEMANTICS\n");

    if (player_count == 0) {
        fprintf(stderr, "No PlayerNetwork entries with readable class identity.\n");
        close(g_fd);
        return 1;
    }

    for (size_t i = 0; i < player_count; ++i) {
        printf("IDENTITY_CANDIDATE,index=%" PRIu32
               ",object=0x%08" PRIx32
               ",local_ptr_match=%d"
               ",avatar_chain=%s"
               ",isLocalPlayer=",
               players[i].dictionary_index, players[i].object,
               players[i].local_pointer_match,
               players[i].avatar_chain_valid ? "VALID" : "UNAVAILABLE");
        if (players[i].local_flag_valid) printf("%u", players[i].local_flag);
        else printf("NA");
        printf(",isTeammate=");
        if (players[i].teammate_flag_valid) printf("%u", players[i].teammate_flag);
        else printf("NA");
        printf(",identity=%s\n", identity_label(&players[i]));
    }

    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);

    unsigned total_complete = 0;
    for (unsigned s = 1; s <= SAMPLE_COUNT; ++s) {
        printf("\nSAMPLE,%u\nELAPSED_MS,%" PRIu64 "\n",
               s, elapsed_ms(&start));
        unsigned sample_complete = 0;

        for (size_t i = 0; i < player_count; ++i) {
            if (sample_player(&players[i])) sample_complete++;
        }

        printf("SAMPLE_PLAYERS_COMPLETE,%u\n", sample_complete);
        printf("SAMPLE_PLAYERS_FAILED,%zu\n", player_count - sample_complete);
        total_complete += sample_complete;

        if (s != SAMPLE_COUNT) usleep(SAMPLE_INTERVAL_US);
    }

    printf("\nPLAYER_SAMPLES_COMPLETE,%u\n",
           total_complete);
    printf("PLAYER_SAMPLES_EXPECTED,%zu\n",
           player_count * (size_t)SAMPLE_COUNT);
    printf("TEST_STATUS,%s\n",
           total_complete == player_count * (size_t)SAMPLE_COUNT
               ? "COMPLETE" : "PARTIAL");

    close(g_fd);
    return 0;
}
