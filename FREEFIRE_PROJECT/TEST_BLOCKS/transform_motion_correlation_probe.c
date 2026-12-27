/*
 * transform_motion_correlation_probe.c
 * Read-only, timed raw-record sampler for com.dts.freefireth (ARM32).
 *
 * Run separately for two phases:
 *   su -c "$HOME/transform_motion_correlation_probe stationary"
 *   su -c "$HOME/transform_motion_correlation_probe moving"
 *
 * Executes the sibling playernetwork_transform_probe binary directly (no shell or HOME lookup) and selects the first
 * PlayerNetwork with a valid managed/native Transform chain.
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
#include <sys/wait.h>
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

static int discover_player_network(uint32_t *player, const char *self_path) {
    char helper_path[4096];
    size_t n = strlen(self_path);
    if (n == 0 || n >= sizeof(helper_path)) {
        fprintf(stderr, "Invalid sampler executable path.\\n");
        return 0;
    }

    memcpy(helper_path, self_path, n + 1);
    char *slash = strrchr(helper_path, '/');
    if (slash) {
        slash[1] = '\\0';
        if (strlen(helper_path) + strlen("playernetwork_transform_probe") >=
            sizeof(helper_path)) {
            fprintf(stderr, "Discovery helper path is too long.\\n");
            return 0;
        }
        strcat(helper_path, "playernetwork_transform_probe");
    } else {
        if (snprintf(helper_path, sizeof(helper_path),
                     "./playernetwork_transform_probe") >=
            (int)sizeof(helper_path)) {
            fprintf(stderr, "Discovery helper path is too long.\\n");
            return 0;
        }
    }

    int pipefd[2];
    if (pipe(pipefd) != 0) {
        fprintf(stderr, "Cannot create discovery pipe: %s\\n", strerror(errno));
        return 0;
    }

    pid_t child = fork();
    if (child < 0) {
        fprintf(stderr, "Cannot fork discovery helper: %s\\n", strerror(errno));
        close(pipefd[0]);
        close(pipefd[1]);
        return 0;
    }
    if (child == 0) {
        close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0) _exit(126);
        close(pipefd[1]);
        char *const args[] = { helper_path, NULL };
        execv(helper_path, args);
        perror("execv playernetwork_transform_probe");
        _exit(127);
    }

    close(pipefd[1]);
    FILE *fp = fdopen(pipefd[0], "r");
    if (!fp) {
        fprintf(stderr, "Cannot read discovery output: %s\\n", strerror(errno));
        close(pipefd[0]);
        int ignored;
        waitpid(child, &ignored, 0);
        return 0;
    }

    char line[512];
    uint32_t candidate = 0;
    pid_t discovery_pid = -1;
    int found = 0;

    while (fgets(line, sizeof(line), fp)) {
        if (!strncmp(line, "PID,", 4)) {
            discovery_pid = (pid_t)strtol(line + 4, NULL, 10);
        } else if (!strncmp(line, "PLAYERNETWORK_RECORD,", 21)) {
            candidate = 0;
        } else if (!strncmp(line, "PLAYER_NETWORK,", 15)) {
            unsigned long v = strtoul(line + 15, NULL, 0);
            if (v <= UINT32_MAX) candidate = (uint32_t)v;
        } else if (!strncmp(line, "NATIVE_TRANSFORM,", 17)) {
            unsigned long v = strtoul(line + 17, NULL, 0);
            if (!found && candidate && v <= UINT32_MAX &&
                ptr_ok((uint32_t)v)) {
                *player = candidate;
                found = 1;
            }
        }
    }
    fclose(fp);

    int child_status = 0;
    while (waitpid(child, &child_status, 0) < 0) {
        if (errno == EINTR) continue;
        fprintf(stderr, "waitpid discovery helper failed: %s\\n",
                strerror(errno));
        return 0;
    }

    if (discovery_pid > 0 && discovery_pid != g_pid) {
        fprintf(stderr, "Discovery PID mismatch: %d vs %d\\n",
                discovery_pid, g_pid);
        return 0;
    }
    if (!found || !WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0) {
        fprintf(stderr, "No valid PlayerNetwork chain found (helper_status=%d).\\n",
                child_status);
        return 0;
    }
    return 1;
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
    if (argc != 2) {
        fprintf(stderr, "Usage: %s stationary|moving\n", argv[0]);
        return 2;
    }
    const char *phase = argv[1];
    if (strcmp(phase, "stationary") && strcmp(phase, "moving")) {
        fprintf(stderr, "Phase must be stationary or moving.\n");
        return 2;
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
    if (!discover_player_network(&player, argv[0])) { close(g_fd); return 1; }
    printf("TEST,TRANSFORM_MOTION_CORRELATION_PROBE\n");
    printf("MODE,READ_ONLY\nTARGET_PACKAGE,com.dts.freefireth\n");
    printf("TARGET_ABI,ARM32_ELF32\nPID,%d\n", g_pid);
    printf("PLAYER_NETWORK_DISCOVERY,AUTO\n");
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
