/*
 * transform_motion_correlation_probe.c
 * Read-only, timed raw-record sampler for com.dts.freefireth (ARM32).
 *
 * Run separately for two phases:
 *   su -c "$HOME/transform_motion_correlation_probe stationary"
 *   su -c "$HOME/transform_motion_correlation_probe moving"
 *
 * Discovers PlayerNetwork directly from the live replication dictionary;
 * no helper executable or shell/path dependency is used.
 * Re-resolves the complete Candidate-A chain on every sample.
 * Does not assign semantic meaning to any raw record word.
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
#define SAMPLE_COUNT 8
#define SAMPLE_INTERVAL_US 1000000
#define RECORD_SIZE 0x30u

#define PLAYER_TRANSFORM_OFFSET 0x38u
#define MANAGED_NATIVE_OFFSET   0x08u
#define NATIVE_HIERARCHY_OFFSET 0x1Cu
#define NATIVE_INDEX_OFFSET     0x20u
#define HIERARCHY_MATRIX_OFFSET 0x18u
#define HIERARCHY_PARENT_OFFSET 0x1Cu

#define OP_MODULE_BASE 0x803
#define GAMEFACADE_GOT_RVA       0x0A150120u
#define GAMEFACADE_TYPEINFO_RVA  0x0A3E7334u
#define CLASS_NAME_OFFSET        0x08u
#define CLASS_STATIC_FIELDS      0x5Cu
#define CURRENT_MATCH_GAME       0x04u
#define MATCH_REPLICATION_DICT   0x6Cu
#define DICT_ENTRIES             0x0Cu
#define DICT_COUNT               0x10u
#define ARRAY_LENGTH             0x0Cu
#define ARRAY_DATA               0x10u
#define ENTRY_STRIDE             0x10u
#define ENTRY_HASH               0x00u
#define ENTRY_VALUE              0x0Cu
#define ENTITY_CACHED_TRANSFORM  0x38u
#define CLASS_SCAN_LIMIT         10000u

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

static uint64_t elapsed_ms(const struct timespec *start) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t sec = (int64_t)now.tv_sec - (int64_t)start->tv_sec;
    int64_t nsec = (int64_t)now.tv_nsec - (int64_t)start->tv_nsec;
    return (uint64_t)(sec * 1000 + nsec / 1000000);
}

static void print_hex(const unsigned char *data, size_t size) {
    for (size_t i = 0; i < size; i++)
        printf("%02X%s", data[i], (i + 1 == size) ? "" : " ");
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

static int get_module_base(uintptr_t *base) {
    ModuleBase req;
    memset(&req, 0, sizeof(req));
    char module_name[] = "libil2cpp.so";
    req.pid = g_pid;
    req.name = module_name;
    errno = 0;
    int ret = ioctl(g_fd, OP_MODULE_BASE, &req);
    if (ret != 0 || req.base == 0) {
        fprintf(stderr, "MODULE_BASE_FAILED,ret=%d,errno=%d\\n", ret, errno);
        return 0;
    }
    *base = req.base;
    printf("MODULE_BASE,0x%08" PRIxPTR "\\n", *base);
    return 1;
}

/* Discover directly from GameFacade -> CurrentMatchGame -> replication dictionary.
 * This is the same first-valid-PlayerNetwork policy as the archived helper. */
static int discover_player_network(uint32_t *player, uint32_t requested_player) {
    uintptr_t module_base = 0;
    if (!get_module_base(&module_base)) return 0;

    uint32_t got_value = 0, facade_class = 0, static_fields = 0;
    uint64_t got_slot = (uint64_t)module_base + GAMEFACADE_GOT_RVA;
    uint64_t expected_cell = (uint64_t)module_base + GAMEFACADE_TYPEINFO_RVA;
    if (got_slot > UINT32_MAX || expected_cell > UINT32_MAX ||
        !read_u32((uintptr_t)got_slot, &got_value) ||
        got_value != (uint32_t)expected_cell) {
        fprintf(stderr, "GAMEFACADE_TYPEINFO_CELL_MISMATCH_OR_READ_FAILURE\\n");
        return 0;
    }
    if (!read_u32(got_value, &facade_class) || !ptr_ok(facade_class) ||
        !read_u32((uintptr_t)facade_class + CLASS_STATIC_FIELDS, &static_fields) ||
        !ptr_ok(static_fields)) {
        fprintf(stderr, "GAMEFACADE_CLASS_OR_STATIC_FIELDS_INVALID\\n");
        return 0;
    }

    uint32_t match_game = 0, dictionary = 0, entries = 0, count = 0, length = 0;
    if (!read_u32((uintptr_t)static_fields + CURRENT_MATCH_GAME, &match_game) ||
        !ptr_ok(match_game) ||
        !read_u32((uintptr_t)match_game + MATCH_REPLICATION_DICT, &dictionary) ||
        !ptr_ok(dictionary) ||
        !read_u32((uintptr_t)dictionary + DICT_ENTRIES, &entries) ||
        !ptr_ok(entries) ||
        !read_u32((uintptr_t)dictionary + DICT_COUNT, &count) ||
        !read_u32((uintptr_t)entries + ARRAY_LENGTH, &length) ||
        count > CLASS_SCAN_LIMIT || length > CLASS_SCAN_LIMIT || count > length) {
        fprintf(stderr, "REPLICATION_DICTIONARY_HEADER_INVALID\\n");
        return 0;
    }
    printf("REPLICATION_DICTIONARY,0x%08" PRIx32 "\\n", dictionary);
    printf("DICTIONARY_COUNT,%" PRIu32 "\\nDICTIONARY_ARRAY_LENGTH,%" PRIu32 "\\n",
           count, length);

    uint32_t found = 0;
    for (uint32_t i = 0; i < length; ++i) {
        uint64_t entry = (uint64_t)entries + ARRAY_DATA + (uint64_t)i * ENTRY_STRIDE;
        if (entry > UINT32_MAX) break;
        uint32_t hash = 0, object = 0, klass = 0, name_ptr = 0;
        if (!read_u32((uintptr_t)entry + ENTRY_HASH, &hash) ||
            (int32_t)hash < 0 ||
            !read_u32((uintptr_t)entry + ENTRY_VALUE, &object) ||
            !ptr_ok(object) ||
            !read_u32(object, &klass) || !ptr_ok(klass) ||
            !read_u32((uintptr_t)klass + CLASS_NAME_OFFSET, &name_ptr))
            continue;

        if (requested_player && object != requested_player) continue;

        char class_name[96] = {0};
        if (!read_remote_string(name_ptr, class_name, sizeof(class_name)) ||
            strcmp(class_name, "PlayerNetwork") != 0)
            continue;

        uint32_t managed = 0, native = 0;
        if (!read_u32((uintptr_t)object + ENTITY_CACHED_TRANSFORM, &managed) ||
            !ptr_ok(managed) ||
            !read_u32((uintptr_t)managed + MANAGED_NATIVE_OFFSET, &native) ||
            !ptr_ok(native))
            continue;

        ++found;
        *player = object;
        printf("PLAYER_NETWORK,0x%08" PRIx32 "\\n", object);
        printf("PLAYER_DICTIONARY_INDEX,%" PRIu32 "\\n", i);
        printf("PLAYER_CLASS_NAME,%s\\n", class_name);
        printf("MANAGED_TRANSFORM,0x%08" PRIx32 "\\n", managed);
        printf("NATIVE_TRANSFORM,0x%08" PRIx32 "\\n", native);
        break;
    }

    printf("PLAYERNETWORK_VALID_CHAINS_FOUND,%" PRIu32 "\\n", found);
    if (!found) fprintf(stderr, "No valid PlayerNetwork chain found in registry.\\n");
    return found != 0;
}

static int take_sample(uint32_t player, unsigned sample,
                       const char *phase, const struct timespec *start) {
    uint32_t managed = 0, native = 0, hierarchy = 0, index = 0;
    uint32_t matrix_base = 0, parent_base = 0, parent_index = 0;

    printf("\nSAMPLE,%u\nPHASE,%s\nELAPSED_MS,%" PRIu64 "\n",
           sample, phase, elapsed_ms(start));

    if (!read_u32((uintptr_t)player + PLAYER_TRANSFORM_OFFSET, &managed) ||
        !ptr_ok(managed)) {
        printf("CHAIN_STATUS,MANAGED_TRANSFORM_INVALID\n");
        return 0;
    }
    if (!read_u32((uintptr_t)managed + MANAGED_NATIVE_OFFSET, &native) ||
        !ptr_ok(native)) {
        printf("CHAIN_STATUS,NATIVE_OBJECT_INVALID\n");
        return 0;
    }
    if (!read_u32((uintptr_t)native + NATIVE_HIERARCHY_OFFSET, &hierarchy) ||
        !ptr_ok(hierarchy)) {
        printf("CHAIN_STATUS,HIERARCHY_INVALID\n");
        return 0;
    }
    if (!read_u32((uintptr_t)native + NATIVE_INDEX_OFFSET, &index)) {
        printf("CHAIN_STATUS,INDEX_READ_FAILED\n");
        return 0;
    }
    if (!read_u32((uintptr_t)hierarchy + HIERARCHY_MATRIX_OFFSET,
                  &matrix_base) || !ptr_ok(matrix_base)) {
        printf("CHAIN_STATUS,MATRIX_BASE_INVALID\n");
        return 0;
    }
    if (!read_u32((uintptr_t)hierarchy + HIERARCHY_PARENT_OFFSET,
                  &parent_base) || !ptr_ok(parent_base)) {
        printf("CHAIN_STATUS,PARENT_BASE_INVALID\n");
        return 0;
    }

    uint64_t record_address =
        (uint64_t)matrix_base + (uint64_t)index * RECORD_SIZE;
    uint64_t parent_address =
        (uint64_t)parent_base + (uint64_t)index * sizeof(uint32_t);

    if (record_address > UINT32_MAX || parent_address > UINT32_MAX) {
        printf("CHAIN_STATUS,ADDRESS_OVERFLOW\n");
        return 0;
    }

    unsigned char record[RECORD_SIZE];
    if (!read_mem((uintptr_t)record_address, record, sizeof(record))) {
        printf("CHAIN_STATUS,RECORD_READ_FAILED\n");
        return 0;
    }
    if (!read_u32((uintptr_t)parent_address, &parent_index)) {
        printf("CHAIN_STATUS,PARENT_READ_FAILED\n");
        return 0;
    }

    printf("MANAGED_TRANSFORM,0x%08" PRIx32 "\n", managed);
    printf("NATIVE_OBJECT,0x%08" PRIx32 "\n", native);
    printf("HIERARCHY,0x%08" PRIx32 "\n", hierarchy);
    printf("TRANSFORM_INDEX,%" PRIu32 "\n", index);
    printf("MATRIX_BASE,0x%08" PRIx32 "\n", matrix_base);
    printf("PARENT_BASE,0x%08" PRIx32 "\n", parent_base);
    printf("RECORD_ADDRESS,0x%08" PRIx64 "\n", record_address);
    printf("PARENT_INDEX_SIGNED,%" PRId32 "\n", (int32_t)parent_index);
    printf("RAW_RECORD_STATUS,EXACT\nRAW_RECORD_0x30=");
    print_hex(record, sizeof(record));
    printf("\nCHAIN_STATUS,SAMPLE_COMPLETE\n");
    return 1;
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 3) {
        fprintf(stderr, "Usage: %s stationary|moving [PlayerNetwork_hex]\n", argv[0]);
        return 2;
    }
    const char *phase = argv[1];
    if (strcmp(phase, "stationary") && strcmp(phase, "moving")) {
        fprintf(stderr, "Phase must be stationary or moving.\n");
        return 2;
    }
    uint32_t requested_player = 0;
    if (argc == 3) {
        char *end = NULL;
        errno = 0;
        unsigned long parsed = strtoul(argv[2], &end, 0);
        if (errno || !end || *end || parsed > UINT32_MAX ||
            !ptr_ok((uint32_t)parsed)) {
            fprintf(stderr, "Invalid PlayerNetwork address: %s\n", argv[2]);
            return 2;
        }
        requested_player = (uint32_t)parsed;
    }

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

    uint32_t player = 0;
    if (!discover_player_network(&player, requested_player)) { close(g_fd); return 1; }
    printf("TEST,TRANSFORM_MOTION_CORRELATION_PROBE\n");
    printf("MODE,READ_ONLY\nTARGET_PACKAGE,com.dts.freefireth\n");
    printf("TARGET_ABI,ARM32_ELF32\nPID,%d\n", g_pid);
    printf("PLAYER_NETWORK_DISCOVERY,%s\n", requested_player ? "EXPLICIT_VALIDATED" : "AUTO");
    printf("PLAYER_NETWORK,0x%08" PRIx32 "\n", player);
    printf("PHASE,%s\nSAMPLE_COUNT,%d\n", phase, SAMPLE_COUNT);
    printf("INTERVAL_MS,1000\n");
    printf("NOTE,RAW_BYTES_ONLY_NO_FIELD_SEMANTICS\n");

    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);

    unsigned complete = 0;
    for (unsigned i = 1; i <= SAMPLE_COUNT; i++) {
        if (take_sample(player, i, phase, &start)) complete++;
        if (i != SAMPLE_COUNT) usleep(SAMPLE_INTERVAL_US);
    }

    printf("\nSAMPLES_COMPLETE,%u\nSAMPLES_FAILED,%u\n",
           complete, SAMPLE_COUNT - complete);
    printf("TEST_STATUS,%s\n",
           complete == SAMPLE_COUNT ? "COMPLETE" : "PARTIAL");
    close(g_fd);
    return complete == SAMPLE_COUNT ? 0 : 1;
}
