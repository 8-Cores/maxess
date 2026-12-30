/*
 * ffth_driver_selftest.c
 * Read-only driver transport validation against this helper's OWN memory.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <unistd.h>

#define DEVICE "/dev/phmeop"
#define OP_READ_MEM 0x801
#define OP_MODULE_BASE 0x803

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

static int read_exact(int fd, pid_t pid, uintptr_t address,
                      void *buffer, size_t size) {
    CopyMemory req;
    memset(&req, 0, sizeof(req));
    req.pid = pid;
    req.addr = address;
    req.buffer = buffer;
    req.size = size;

    errno = 0;
    int ret = ioctl(fd, OP_READ_MEM, &req);
    int saved_errno = errno;
    if (ret != (int)size) {
        fprintf(stderr,
                "READ_EXACT,FAIL,address=0x%" PRIxPTR
                ",requested=%zu,returned=%d,errno=%d (%s)\n",
                address, size, ret, saved_errno,
                saved_errno ? strerror(saved_errno) : "none");
        return 0;
    }

    printf("READ_EXACT,OK,address=0x%" PRIxPTR
           ",requested=%zu,returned=%d\n",
           address, size, ret);
    return 1;
}

int main(void) {
    static const uint8_t sentinel[16] = {
        0x46, 0x46, 0x54, 0x48, 0x2D, 0x44, 0x52, 0x56,
        0x2D, 0x52, 0x45, 0x41, 0x44, 0x2D, 0x31, 0x00
    };
    uint8_t observed[sizeof(sentinel)];
    memset(observed, 0, sizeof(observed));

    const pid_t self = getpid();
    printf("PROCESS_SELF,PID=%d,EUID=%d\n", (int)self, (int)geteuid());

    errno = 0;
    int fd = open(DEVICE, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        int saved_errno = errno;
        fprintf(stderr, "DRIVER_OPEN,FAIL,path=%s,errno=%d (%s)\n",
                DEVICE, saved_errno, strerror(saved_errno));
        puts("TEST_STATUS,FAIL,stage=driver_open");
        return 10;
    }
    printf("DRIVER_OPEN,OK,path=%s\n", DEVICE);

    char module_name[] = "libc.so";
    ModuleBase module;
    memset(&module, 0, sizeof(module));
    module.pid = self;
    module.name = module_name;

    errno = 0;
    int module_ret = ioctl(fd, OP_MODULE_BASE, &module);
    int module_errno = errno;
    if (module_ret != 0 || module.base == 0) {
        fprintf(stderr,
                "MODULE_BASE,FAIL,module=%s,returned=%d,base=0x%" PRIxPTR
                ",errno=%d (%s)\n",
                module_name, module_ret, module.base, module_errno,
                module_errno ? strerror(module_errno) : "none");
        close(fd);
        puts("TEST_STATUS,FAIL,stage=module_base_self");
        return 11;
    }
    printf("MODULE_BASE,OK,module=%s,base=0x%" PRIxPTR "\n",
           module_name, module.base);

    const uintptr_t source = (uintptr_t)&sentinel[0];
    if (!read_exact(fd, self, source, observed, sizeof(observed))) {
        close(fd);
        puts("TEST_STATUS,FAIL,stage=exact_read_self");
        return 12;
    }

    if (memcmp(sentinel, observed, sizeof(sentinel)) != 0) {
        fprintf(stderr, "READ_COMPARE,FAIL,expected=");
        for (size_t i = 0; i < sizeof(sentinel); ++i)
            fprintf(stderr, "%02x", sentinel[i]);
        fprintf(stderr, ",actual=");
        for (size_t i = 0; i < sizeof(observed); ++i)
            fprintf(stderr, "%02x", observed[i]);
        fputc('\n', stderr);
        close(fd);
        puts("TEST_STATUS,FAIL,stage=byte_compare");
        return 13;
    }

    puts("READ_COMPARE,OK,bytes=16");
    close(fd);
    puts("DRIVER_CLOSE,OK");
    puts("TEST_STATUS,PASS,scope=self_process_only");
    return 0;
}
