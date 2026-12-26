/*
 * playernetwork_transform_probe.c
 * Read-only ARM32 probe for com.dts.freefireth.
 *
 * Produces PLAYER_NETWORK addresses for the follow-up
 * transform_hierarchy_snapshot_probe:
 *   su -c "$HOME/transform_hierarchy_snapshot_probe 0xPLAYER_NETWORK"
 *
 * Candidate A/B are diagnostic comparisons only. Raw matrix records are
 * captured without assigning World Position semantics.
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
#include <sys/types.h>
#include <unistd.h>

#define DEVICE "/dev/phmeop"
#define OP_READ_MEM    0x801
#define OP_MODULE_BASE 0x803

#define GAMEFACADE_GOT_RVA       0x0A150120u
#define GAMEFACADE_TYPEINFO_RVA  0x0A3E7334u

#define CLASS_NAME_OFFSET        0x08u
#define CLASS_NAMESPACE_OFFSET   0x0Cu
#define CLASS_STATIC_FIELDS      0x5Cu

#define CURRENT_MATCH_GAME       0x04u
#define MATCH_REPLICATION_DICT   0x6Cu

#define DICT_ENTRIES             0x0Cu
#define DICT_COUNT               0x10u

#define ARRAY_LENGTH             0x0Cu
#define ARRAY_DATA               0x10u

#define ENTRY_STRIDE             0x10u
#define ENTRY_HASH               0x00u
#define ENTRY_KEY                0x08u
#define ENTRY_VALUE              0x0Cu

#define ENTITY_CACHED_TRANSFORM  0x38u
#define MANAGED_NATIVE_POINTER   0x08u

#define MATRIX_STRIDE            0x30u
#define MATRIX_LIST_FIELD        0x18u
#define MATRIX_PARENT_FIELD      0x1Cu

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
    /* Object, class, and data pointers read as uint32_t. */
    return p >= 0x10000u && p < 0xF0000000u && (p & 3u) == 0;
}

static int string_ptr_ok(uint32_t p) {
    /* IL2CPP class-name/namespace strings are char* and need not be aligned. */
    return p >= 0x10000u && p < 0xF0000000u;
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
            ",requested=%zu,ioctl_return=%d,errno=%d,%s\n",
            address, size, ret, saved_errno, strerror(saved_errno));
        return 0;
    }
    return 1;
}

static int read_u32(uintptr_t address, uint32_t *out) {
    *out = 0;
    return read_mem(address, out, sizeof(*out));
}

static int read_remote_string(uint32_t address, char *out, size_t cap) {
    if (!string_ptr_ok(address) || cap < 2) return 0;

    for (size_t i = 0; i < cap - 1; i++) {
        char c = 0;
        if (!read_mem((uintptr_t)address + i, &c, 1)) return 0;
        out[i] = c;
        if (c == '\0') return 1;
    }
    out[cap - 1] = '\0';
    return 1;
}

static int read_class_name(uint32_t klass, char *name, size_t cap) {
    uint32_t name_ptr = 0;
    if (!ptr_ok(klass)) return 0;

    if (!read_u32((uintptr_t)klass + CLASS_NAME_OFFSET, &name_ptr)) {
        printf("CLASS_NAME_POINTER_STATUS,READ_FAILED\n");
        return 0;
    }

    printf("CLASS_NAME_POINTER,0x%08" PRIx32 "\n", name_ptr);
    if (!string_ptr_ok(name_ptr)) {
        printf("CLASS_NAME_POINTER_STATUS,INVALID\n");
        return 0;
    }

    if (!read_remote_string(name_ptr, name, cap)) {
        printf("CLASS_NAME_STRING_STATUS,READ_FAILED\n");
        return 0;
    }

    printf("CLASS_NAME,%s\n", name);
    return 1;
}

static void optional_class_metadata(uint32_t klass) {
    uint32_t name_ptr = 0, namespace_ptr = 0;
    char name[128] = {0}, namesp[128] = {0};

    printf("FACADE_CLASS_METADATA,OPTIONAL\n");

    if (!read_u32((uintptr_t)klass + CLASS_NAME_OFFSET, &name_ptr)) {
        printf("FACADE_NAME_POINTER,READ_FAILED\n");
    } else {
        printf("FACADE_NAME_POINTER,0x%08" PRIx32 "\n", name_ptr);
        if (string_ptr_ok(name_ptr) &&
            read_remote_string(name_ptr, name, sizeof(name)))
            printf("FACADE_CLASS_NAME,%s\n", name);
        else
            printf("FACADE_CLASS_NAME,UNAVAILABLE\n");
    }

    if (!read_u32((uintptr_t)klass + CLASS_NAMESPACE_OFFSET,
                  &namespace_ptr)) {
        printf("FACADE_NAMESPACE_POINTER,READ_FAILED\n");
    } else {
        printf("FACADE_NAMESPACE_POINTER,0x%08" PRIx32 "\n",
               namespace_ptr);
        if (namespace_ptr == 0)
            printf("FACADE_NAMESPACE,\n");
        else if (string_ptr_ok(namespace_ptr) &&
                 read_remote_string(namespace_ptr, namesp, sizeof(namesp)))
            printf("FACADE_NAMESPACE,%s\n", namesp);
        else
            printf("FACADE_NAMESPACE,UNAVAILABLE\n");
    }
    printf("FACADE_CLASS_METADATA,OPTIONAL_COMPLETE\n");
}

static pid_t find_target_pid(void) {
    FILE *fp = popen("ps -A -o PID,NAME", "r");
    if (!fp) return -1;

    char line[512];
    pid_t found = -1;

    while (fgets(line, sizeof(line), fp)) {
        int pid = 0;
        char name[256] = {0};
        if (sscanf(line, "%d %255s", &pid, name) != 2) continue;

        if (strcmp(name, "com.dts.freefireth") == 0 ||
            strncmp(name, "com.dts.freefireth:", 19) == 0) {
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

    printf("MODULE_BASE_IOCTL_RETURN,%d\n", ret);
    printf("MODULE_BASE_ERRNO,%d\n", saved_errno);

    if (ret != 0 || req.base == 0) return 0;
    *base = req.base;
    printf("MODULE_BASE,0x%08" PRIxPTR "\n", *base);
    return 1;
}

static int inspect_layout(const char *tag, uint32_t native_transform,
                          uint32_t matrix_offset, uint32_t index_offset) {
    uint32_t hierarchy = 0, index = 0;
    printf("\nTRANSFORM_LAYOUT,%s\n", tag);

    if (!read_u32((uintptr_t)native_transform + matrix_offset, &hierarchy)) {
        printf("%s_HIERARCHY_POINTER,READ_FAILED\n", tag);
        return 0;
    }
    if (!read_u32((uintptr_t)native_transform + index_offset, &index)) {
        printf("%s_INDEX,READ_FAILED\n", tag);
        return 0;
    }

    printf("%s_HIERARCHY_POINTER,0x%08" PRIx32 "\n", tag, hierarchy);
    printf("%s_INDEX,%" PRIu32 "\n", tag, index);

    if (!ptr_ok(hierarchy)) {
        printf("%s_LAYOUT_STATUS,INVALID_HIERARCHY_POINTER\n", tag);
        return 0;
    }

    uint32_t matrix_list = 0, parent_array = 0;
    if (!read_u32((uintptr_t)hierarchy + MATRIX_LIST_FIELD, &matrix_list)) {
        printf("%s_MATRIX_LIST_STATUS,READ_FAILED\n", tag);
        return 0;
    }
    if (!read_u32((uintptr_t)hierarchy + MATRIX_PARENT_FIELD, &parent_array)) {
        printf("%s_PARENT_ARRAY_STATUS,READ_FAILED\n", tag);
        return 0;
    }

    printf("%s_MATRIX_LIST,0x%08" PRIx32 "\n", tag, matrix_list);
    printf("%s_PARENT_ARRAY,0x%08" PRIx32 "\n", tag, parent_array);

    if (!ptr_ok(matrix_list) || !ptr_ok(parent_array)) {
        printf("%s_LAYOUT_STATUS,INVALID_BUFFER_POINTER\n", tag);
        return 0;
    }

    /* Diagnostic guard only; not a verified backing-buffer capacity. */
    if (index >= 8192u) {
        printf("%s_RECORD_STATUS,INDEX_OUTSIDE_DIAGNOSTIC_BOUND\n", tag);
        return 0;
    }

    uint64_t record_address =
        (uint64_t)matrix_list + (uint64_t)index * MATRIX_STRIDE;
    uint64_t parent_address =
        (uint64_t)parent_array + (uint64_t)index * 4u;

    if (record_address > UINT32_MAX || parent_address > UINT32_MAX) {
        printf("%s_RECORD_STATUS,ADDRESS_OVERFLOW\n", tag);
        return 0;
    }

    unsigned char record[MATRIX_STRIDE] = {0};
    uint32_t parent_index = 0;

    if (!read_mem((uintptr_t)record_address, record, sizeof(record))) {
        printf("%s_CURRENT_RECORD,READ_FAILED\n", tag);
        return 0;
    }
    if (!read_u32((uintptr_t)parent_address, &parent_index)) {
        printf("%s_PARENT_INDEX,READ_FAILED\n", tag);
        return 0;
    }

    printf("%s_PARENT_INDEX,%" PRIu32 "\n", tag, parent_index);
    printf("%s_CURRENT_RECORD,", tag);
    for (size_t i = 0; i < sizeof(record); i++) printf("%02X", record[i]);
    printf("\n");

    if (parent_index < 8192u) {
        uint64_t parent_record_address =
            (uint64_t)matrix_list + (uint64_t)parent_index * MATRIX_STRIDE;
        if (parent_record_address <= UINT32_MAX) {
            unsigned char parent_record[MATRIX_STRIDE] = {0};
            if (read_mem((uintptr_t)parent_record_address,
                         parent_record, sizeof(parent_record))) {
                printf("%s_PARENT_RECORD,", tag);
                for (size_t i = 0; i < sizeof(parent_record); i++)
                    printf("%02X", parent_record[i]);
                printf("\n");
            } else {
                printf("%s_PARENT_RECORD,READ_FAILED\n", tag);
            }
        }
    } else {
        printf("%s_PARENT_RECORD,INDEX_OUTSIDE_DIAGNOSTIC_BOUND\n", tag);
    }

    printf("%s_LAYOUT_STATUS,RAW_DATA_CAPTURED_NOT_VALIDATED\n", tag);
    return 1;
}

int main(void) {
    printf("TEST,PLAYERNETWORK_TRANSFORM_PROBE_FOR_SNAPSHOT\n");
    printf("MODE,READ_ONLY\n");
    printf("TARGET_PACKAGE,com.dts.freefireth\n");
    printf("TARGET_ABI,ARM32_ELF32\n");

    g_pid = find_target_pid();
    if (g_pid <= 0) {
        printf("ERROR,TARGET_PROCESS_NOT_FOUND\n");
        return 1;
    }
    printf("PID,%d\n", g_pid);

    g_fd = open(DEVICE, O_RDWR);
    if (g_fd < 0) {
        printf("ERROR,DRIVER_OPEN_FAILED,errno=%d,%s\n",
               errno, strerror(errno));
        return 1;
    }

    uintptr_t base = 0;
    if (!get_module_base(&base)) {
        printf("ERROR,MODULE_BASE_NOT_RESOLVED\n");
        close(g_fd);
        return 1;
    }

    uintptr_t got_slot = base + GAMEFACADE_GOT_RVA;
    uint32_t got_value = 0;
    printf("GAMEFACADE_GOT_SLOT,0x%08" PRIxPTR "\n", got_slot);

    if (!read_u32(got_slot, &got_value)) {
        printf("ERROR,GAMEFACADE_GOT_SLOT_READ_FAILED\n");
        close(g_fd);
        return 1;
    }
    printf("GAMEFACADE_GOT_VALUE,0x%08" PRIx32 "\n", got_value);

    uintptr_t expected_cell = base + GAMEFACADE_TYPEINFO_RVA;
    printf("EXPECTED_TYPEINFO_CELL,0x%08" PRIxPTR "\n", expected_cell);

    if (got_value != (uint32_t)expected_cell) {
        printf("ERROR,GAMEFACADE_TYPEINFO_CELL_MISMATCH\n");
        close(g_fd);
        return 1;
    }

    uint32_t facade_class = 0;
    if (!read_u32(got_value, &facade_class)) {
        printf("ERROR,GAMEFACADE_TYPEINFO_DEREFERENCE_FAILED\n");
        close(g_fd);
        return 1;
    }
    printf("GAMEFACADE_CLASS,0x%08" PRIx32 "\n", facade_class);

    if (!ptr_ok(facade_class)) {
        printf("ERROR,GAMEFACADE_CLASS_POINTER_INVALID\n");
        close(g_fd);
        return 1;
    }
    optional_class_metadata(facade_class);

    uint32_t static_fields = 0;
    if (!read_u32((uintptr_t)facade_class + CLASS_STATIC_FIELDS,
                  &static_fields)) {
        printf("ERROR,FACADE_STATIC_FIELDS_POINTER_READ_FAILED\n");
        close(g_fd);
        return 1;
    }
    printf("STATIC_FIELDS,0x%08" PRIx32 "\n", static_fields);

    if (!ptr_ok(static_fields)) {
        printf("ERROR,FACADE_STATIC_FIELDS_POINTER_INVALID\n");
        close(g_fd);
        return 1;
    }

    uint32_t match_game = 0;
    if (!read_u32((uintptr_t)static_fields + CURRENT_MATCH_GAME,
                  &match_game)) {
        printf("ERROR,CURRENT_MATCH_GAME_READ_FAILED\n");
        close(g_fd);
        return 1;
    }
    printf("CURRENT_MATCH_GAME,0x%08" PRIx32 "\n", match_game);

    if (!ptr_ok(match_game)) {
        printf("ERROR,CURRENT_MATCH_GAME_INVALID\n");
        close(g_fd);
        return 1;
    }

    uint32_t dictionary = 0;
    if (!read_u32((uintptr_t)match_game + MATCH_REPLICATION_DICT,
                  &dictionary)) {
        printf("ERROR,REPLICATION_DICTIONARY_READ_FAILED\n");
        close(g_fd);
        return 1;
    }
    printf("REPLICATION_DICTIONARY,0x%08" PRIx32 "\n", dictionary);

    if (!ptr_ok(dictionary)) {
        printf("ERROR,REPLICATION_DICTIONARY_INVALID\n");
        close(g_fd);
        return 1;
    }

    uint32_t entries_array = 0, count = 0;
    if (!read_u32((uintptr_t)dictionary + DICT_ENTRIES, &entries_array) ||
        !read_u32((uintptr_t)dictionary + DICT_COUNT, &count)) {
        printf("ERROR,DICTIONARY_HEADER_READ_FAILED\n");
        close(g_fd);
        return 1;
    }
    printf("DICTIONARY_ENTRIES_ARRAY,0x%08" PRIx32 "\n", entries_array);
    printf("DICTIONARY_COUNT,%" PRIu32 "\n", count);

    if (!ptr_ok(entries_array) || count > 10000u) {
        printf("ERROR,DICTIONARY_HEADER_INVALID\n");
        close(g_fd);
        return 1;
    }

    uint32_t array_length = 0;
    if (!read_u32((uintptr_t)entries_array + ARRAY_LENGTH, &array_length)) {
        printf("ERROR,ENTRIES_ARRAY_LENGTH_READ_FAILED\n");
        close(g_fd);
        return 1;
    }
    printf("DICTIONARY_ARRAY_LENGTH,%" PRIu32 "\n", array_length);

    if (array_length > 10000u || count > array_length) {
        printf("ERROR,DICTIONARY_ARRAY_BOUNDS_INVALID\n");
        close(g_fd);
        return 1;
    }

    uint32_t nonnegative_hash_slots_seen = 0;
    uint32_t playernetwork_objects = 0;
    uint32_t valid_transform_chains = 0;

    for (uint32_t i = 0; i < array_length; i++) {
        uint64_t entry_address =
            (uint64_t)entries_array + ARRAY_DATA +
            (uint64_t)i * ENTRY_STRIDE;
        if (entry_address > UINT32_MAX) break;

        uint32_t hash = 0;
        if (!read_u32((uintptr_t)entry_address + ENTRY_HASH, &hash))
            continue;
        if ((int32_t)hash < 0) continue;

        nonnegative_hash_slots_seen++;

        uint32_t key = 0, object = 0;
        if (!read_u32((uintptr_t)entry_address + ENTRY_KEY, &key) ||
            !read_u32((uintptr_t)entry_address + ENTRY_VALUE, &object))
            continue;
        if (!ptr_ok(object)) continue;

        uint32_t object_class = 0;
        if (!read_u32(object, &object_class) || !ptr_ok(object_class))
            continue;

        char class_name[128] = {0};
        if (!read_class_name(object_class, class_name, sizeof(class_name)))
            continue;
        if (strcmp(class_name, "PlayerNetwork") != 0) continue;

        playernetwork_objects++;
        printf("\nPLAYERNETWORK_RECORD,%u\n", playernetwork_objects);
        printf("DICTIONARY_INDEX,%" PRIu32 "\n", i);
        printf("DICTIONARY_KEY,%" PRIu32 "\n", key);

        /* This exact address is the argv value for the next snapshot probe. */
        printf("PLAYER_NETWORK,0x%08" PRIx32 "\n", object);
        printf("NEXT_TEST_ARGUMENT,0x%08" PRIx32 "\n", object);
        printf("PLAYER_OBJECT,0x%08" PRIx32 "\n", object);
        printf("PLAYER_CLASS,0x%08" PRIx32 "\n", object_class);

        uint32_t managed_transform = 0;
        if (!read_u32((uintptr_t)object + ENTITY_CACHED_TRANSFORM,
                      &managed_transform)) {
            printf("MANAGED_TRANSFORM_STATUS,READ_FAILED\n");
            continue;
        }
        printf("MANAGED_TRANSFORM,0x%08" PRIx32 "\n", managed_transform);

        if (!ptr_ok(managed_transform)) {
            printf("MANAGED_TRANSFORM_STATUS,NULL_OR_INVALID\n");
            continue;
        }

        uint32_t native_transform = 0;
        if (!read_u32((uintptr_t)managed_transform + MANAGED_NATIVE_POINTER,
                      &native_transform)) {
            printf("NATIVE_TRANSFORM_STATUS,READ_FAILED\n");
            continue;
        }
        printf("NATIVE_TRANSFORM,0x%08" PRIx32 "\n", native_transform);

        if (!ptr_ok(native_transform)) {
            printf("NATIVE_TRANSFORM_STATUS,NULL_OR_INVALID\n");
            continue;
        }

        valid_transform_chains++;

        uint32_t raw_1c = 0, raw_20 = 0, raw_24 = 0;
        int r1 = read_u32((uintptr_t)native_transform + 0x1C, &raw_1c);
        int r2 = read_u32((uintptr_t)native_transform + 0x20, &raw_20);
        int r3 = read_u32((uintptr_t)native_transform + 0x24, &raw_24);

        if (r1) printf("NATIVE_RAW_1C,0x%08" PRIx32 "\n", raw_1c);
        else   printf("NATIVE_RAW_1C,UNREADABLE\n");
        if (r2) printf("NATIVE_RAW_20,0x%08" PRIx32 "\n", raw_20);
        else   printf("NATIVE_RAW_20,UNREADABLE\n");
        if (r3) printf("NATIVE_RAW_24,0x%08" PRIx32 "\n", raw_24);
        else   printf("NATIVE_RAW_24,UNREADABLE\n");

        if (r1 && r2) inspect_layout("A", native_transform, 0x1C, 0x20);
        if (r2 && r3) inspect_layout("B", native_transform, 0x20, 0x24);
    }

    printf("\nNONNEGATIVE_HASH_SLOTS_SEEN,%" PRIu32 "\n", nonnegative_hash_slots_seen);
    printf("PLAYERNETWORK_OBJECTS_FOUND,%" PRIu32 "\n",
           playernetwork_objects);
    printf("VALID_MANAGED_NATIVE_TRANSFORM_CHAINS,%" PRIu32 "\n",
           valid_transform_chains);
    printf("NEXT_TEST_INPUT,PLAYER_NETWORK_FIELD\n");
    printf("NOTE,HASH_SLOT_COUNT_IS_NOT_DICTIONARY_COUNT\n");
    printf("TEST_STATUS,READ_ONLY_COMPLETE\n");

    close(g_fd);
    return 0;
}
