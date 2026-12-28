#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define SOCKET_NAME "termux_overlay_v1"
#define MAX_VALUE 16384

static void usage(const char *name) {
    fprintf(stderr,
            "Usage:\n"
            "  %s rect <x> <y> <width> <height>\n"
            "  %s clear\n", name, name);
}

static int parse_int(const char *s, int *out) {
    char *end = NULL;
    long value;

    if (!s || !*s) return -1;
    errno = 0;
    value = strtol(s, &end, 10);
    if (errno || end == s || *end || value < INT_MIN || value > INT_MAX)
        return -1;
    *out = (int)value;
    return 0;
}

static int send_all(int fd, const char *data, size_t length) {
    size_t done = 0;
    while (done < length) {
        ssize_t n = send(fd, data + done, length - done, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) {
            errno = EPIPE;
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static int connect_overlay(void) {
    struct sockaddr_un address;
    const size_t name_len = sizeof(SOCKET_NAME) - 1;
    const socklen_t address_len =
        (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + name_len);
    int fd;

    if (name_len + 1 > sizeof(address.sun_path)) {
        errno = ENAMETOOLONG;
        return -1;
    }

    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    address.sun_path[0] = '\0';
    memcpy(address.sun_path + 1, SOCKET_NAME, name_len);

    if (connect(fd, (struct sockaddr *)&address, address_len) < 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    return fd;
}

int main(int argc, char **argv) {
    char command[128];
    char reply[128];
    int length;
    int fd;
    ssize_t n;

    if (argc == 2 && strcmp(argv[1], "clear") == 0) {
        length = snprintf(command, sizeof(command), "CLEAR\n");
    } else if (argc == 6 && strcmp(argv[1], "rect") == 0) {
        int x, y, width, height;
        if (parse_int(argv[2], &x) || parse_int(argv[3], &y) ||
            parse_int(argv[4], &width) || parse_int(argv[5], &height) ||
            x < 0 || y < 0 || width <= 0 || height <= 0 ||
            x > MAX_VALUE || y > MAX_VALUE ||
            width > MAX_VALUE || height > MAX_VALUE) {
            fprintf(stderr, "Invalid rectangle values (allowed range 0..%d; "
                            "width and height must be positive).\n", MAX_VALUE);
            usage(argv[0]);
            return 2;
        }
        length = snprintf(command, sizeof(command), "RECT %d %d %d %d\n",
                          x, y, width, height);
    } else {
        usage(argv[0]);
        return 2;
    }

    if (length < 0 || (size_t)length >= sizeof(command)) {
        fprintf(stderr, "Could not format command.\n");
        return 1;
    }

    fd = connect_overlay();
    if (fd < 0) {
        fprintf(stderr, "Cannot connect to @%s: %s\n",
                SOCKET_NAME, strerror(errno));
        fprintf(stderr, "The Android LocalSocket receiver is not running yet.\n");
        return 1;
    }

    if (send_all(fd, command, (size_t)length) < 0) {
        fprintf(stderr, "Send failed: %s\n", strerror(errno));
        close(fd);
        return 1;
    }

    {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int ready = poll(&pfd, 1, 1500);
        if (ready <= 0) {
            fprintf(stderr, "No server acknowledgement within 1500 ms.\\n");
            close(fd);
            return 1;
        }
    }

    n = recv(fd, reply, sizeof(reply) - 1, 0);
    if (n < 0) {
        fprintf(stderr, "Receive failed: %s\n", strerror(errno));
        close(fd);
        return 1;
    }
    reply[n] = '\0';
    close(fd);

    if (strncmp(reply, "OK", 2) == 0) {
        printf("%s", reply);
        return 0;
    }

    fprintf(stderr, "Server rejected command: %s", reply);
    return 1;
}
