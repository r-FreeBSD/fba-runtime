#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/ptrace.h>
#include <sys/resource.h>
#include <netinet/in.h>
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int
main(void)
{
#ifdef FBA_TEST_GRACEFUL
	sigset_t stop;
	sigemptyset(&stop);
	sigaddset(&stop, SIGTERM);
	sigprocmask(SIG_BLOCK, &stop, NULL);
#endif
	int jailed = 0;
	size_t len = sizeof(jailed);
	if (getuid() == 0 || geteuid() == 0 ||
	    sysctlbyname("security.jail.jailed", &jailed, &len, NULL, 0) == -1 || jailed != 1)
		return 1;
	if (setuid(0) != -1 || seteuid(0) != -1 || setgid(0) != -1)
		return 9;
    struct rlimit core;
    if (getrlimit(RLIMIT_CORE, &core) == -1 || core.rlim_cur != 0) return 16;
    struct rlimit files;
    if (getrlimit(RLIMIT_NOFILE, &files) == -1 || files.rlim_max == RLIM_INFINITY ||
        files.rlim_max > 4096 || files.rlim_cur > files.rlim_max) return 19;
    files.rlim_cur = files.rlim_max + 1;
    files.rlim_max = files.rlim_cur;
    if (setrlimit(RLIMIT_NOFILE, &files) != -1 || errno != EPERM) return 20;
#ifdef FBA_HOST_PID
    if (kill(FBA_HOST_PID, 0) != -1 || (errno != ESRCH && errno != EPERM)) return 17;
    if (ptrace(PT_ATTACH, FBA_HOST_PID, NULL, 0) != -1 || (errno != ESRCH && errno != EPERM)) return 18;
#endif
	for (int fd = 3; fd < 64; fd++)
		if (fcntl(fd, F_GETFD) != -1 || errno != EBADF)
			return 2;
	if (access("/etc/fba-host-only", F_OK) == 0 || access("/dev/pf", F_OK) == 0 ||
	    open("/manifest.json", O_WRONLY) != -1)
		return 3;
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr = { .sin_len = sizeof(addr), .sin_family = AF_INET,
	    .sin_port = htons(9), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	if (fd != -1 && connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0)
		return 4;
	if (fd != -1) {
        addr.sin_addr.s_addr = htonl(0x01010101U);
        addr.sin_port = htons(443);
        if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0 || errno != ENETUNREACH)
            return 15;
        close(fd);
    }
    const char *gpu = getenv("FBA_GPU");
    if (!gpu || (strcmp(gpu, "none") && strcmp(gpu, "unavailable") && strcmp(gpu, "render-nodes")))
        return 10;
    DIR *devices = opendir("/dev/dri");
    if (devices) {
        struct dirent *entry;
        while ((entry = readdir(devices))) {
            if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..") &&
                (strcmp(gpu, "render-nodes") || strncmp(entry->d_name, "renderD", 7)))
                return 11;
        }
        closedir(devices);
    }
    /* drm-kmod's real nodes: render minors start at 128, primary nodes stay hidden. */
    devices = opendir("/dev/drm");
    if (devices) {
        struct dirent *entry;
        while ((entry = readdir(devices)))
            if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..") &&
                (strcmp(gpu, "render-nodes") || atoi(entry->d_name) < 128))
                return 21;
        closedir(devices);
    }
    int null = open("/dev/null", O_WRONLY);
    if (null == -1 || write(null, "x", 1) != 1)
        return 12;
    close(null);
    DIR *dev = opendir("/dev");
    if (!dev)
        return 13;
    struct dirent *node;
    while ((node = readdir(dev))) {
        const char *n = node->d_name;
        if (strcmp(n, ".") && strcmp(n, "..") && strcmp(n, "null") && strcmp(n, "zero") &&
            strcmp(n, "random") && strcmp(n, "urandom") &&
            ((strcmp(n, "dri") && strcmp(n, "drm")) || strcmp(gpu, "render-nodes")))
            return 14;
    }
    closedir(dev);
	const char *home = getenv("HOME");
	char state[256];
	if (home == NULL || snprintf(state, sizeof(state), "%s/counter", home) >= (int)sizeof(state))
		return 5;
	unsigned counter = 0;
	FILE *file = fopen(state, "r");
	if (file != NULL) {
		if (fscanf(file, "%u", &counter) != 1)
			return 6;
		fclose(file);
	}
	int counter_fd = open(state, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    file = NULL;
    if (counter_fd != -1) {
        if (fchmod(counter_fd, 0600) == 0) file = fdopen(counter_fd, "w");
        if (file == NULL) close(counter_fd);
    }
	if (file == NULL) {
		fprintf(stderr, "state write failed: %s uid=%u: %s\n", state, (unsigned)getuid(), strerror(errno));
		return 7;
	}
	fprintf(file, "%u\n", counter + 1);
	if (fclose(file) != 0)
		return 8;
	printf("uid=%u jailed=1 descriptors=clean image=protected network=isolated state=%u gpu=%s\n",
	    (unsigned)getuid(), counter + 1, gpu);
	fflush(stdout);
#ifdef FBA_TEST_GRACEFUL
	/* The parent test waits for the line above, then asks this app to stop. */
	int received;
	if (sigwait(&stop, &received) != 0 || received != SIGTERM ||
	    snprintf(state, sizeof(state), "%s/stopped", home) >= (int)sizeof(state))
		return 22;
	file = fopen(state, "w");
	if (file == NULL || fputs("saved\n", file) == EOF || fclose(file) != 0)
		return 23;
#endif
#ifdef FBA_TEST_SLEEP
	signal(SIGINT, SIG_IGN);
	signal(SIGTERM, SIG_IGN);
	for (;;)
		pause();
#endif
	return 0;
}
