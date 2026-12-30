/* Shared FreeBSD API exercise for the Zig and Objective-C console samples. */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int connects(const char *ip, unsigned port)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (fd == -1) return 0;
    struct sockaddr_in address = { .sin_len = sizeof(address), .sin_family = AF_INET,
        .sin_port = htons(port) };
    inet_pton(AF_INET, ip, &address.sin_addr);
    int result = connect(fd, (struct sockaddr *)&address, sizeof(address));
    if (result == -1 && errno == EINPROGRESS) {
        struct pollfd ready = { .fd = fd, .events = POLLOUT };
        int error = -1;
        socklen_t size = sizeof(error);
        result = poll(&ready, 1, 700) == 1 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0 ? 0 : -1;
    }
    close(fd);
    return result == 0;
}

int fba_probe(const char *language)
{
    int jailed = 0, count = 0;
    size_t size = sizeof(jailed);
    if (getuid() == 0 || sysctlbyname("security.jail.jailed", &jailed, &size, NULL, 0) || !jailed ||
        access("/tmp/fba-language-host-canary", F_OK) == 0 || access("/dev/pf", F_OK) == 0)
        return 1;
    FILE *file = fopen("counter", "r");
    if (file) {
        int valid = fscanf(file, "%d", &count) == 1;
        fclose(file);
        if (!valid || count < 0 || count == INT_MAX) return 2;
    } else if (errno != ENOENT) return 2;
    int counter_fd = open("counter", O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    file = NULL;
    if (counter_fd != -1) {
        if (fchmod(counter_fd, 0600) == 0) file = fdopen(counter_fd, "w");
        if (file == NULL) close(counter_fd);
    }
    if (!file) return 2;
    int written = fprintf(file, "%d\n", ++count) > 0;
    if (fclose(file) || !written) return 2;
    int tcp = connects("1.1.1.1", 443);
    if (connects("10.253.0.1", 22) || connects("169.254.169.254", 80)) return 3;
    const char *network = getenv("FBA_NETWORK");
    if (!network) return 4;
    printf("language=%s uid=%u jailed=%d network=%s tcp=%d private=denied counter=%d\n",
        language, (unsigned)getuid(), jailed, network, tcp, count);
    return 0;
}
