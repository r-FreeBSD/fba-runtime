/* Bounded workload for the disposable FreeBSD resource limits test. */
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define MIB (1024UL * 1024UL)

static int
check_responsiveness(const char *marker)
{
	char ack;
	struct pollfd input = { .fd = STDIN_FILENO, .events = POLLIN };
	puts(marker);
	fflush(stdout);
	return poll(&input, 1, 12000) == 1 && read(STDIN_FILENO, &ack, 1) == 1 && ack == 'x';
}

static int
check_process_limit(void)
{
	pid_t children[64];
	size_t count = 0;
	errno = 0;
	for (; count < sizeof(children) / sizeof(children[0]); count++) {
		pid_t pid = fork();
		if (pid == -1)
			break;
		if (pid == 0) {
			for (;;)
				pause();
		}
		children[count] = pid;
	}
	int expected = count == 63 && errno == EAGAIN &&
	    check_responsiveness("process-limit-hit");
	for (size_t i = 0; i < count; i++) {
		kill(children[i], SIGKILL);
		waitpid(children[i], NULL, 0);
	}
	return expected;
}

static int
check_memory_limit(void)
{
	int release[2];
	if (pipe(release) == -1)
		return 0;
	pid_t child = fork();
	if (child == 0) {
		close(release[1]);
		char ready;
		if (read(release[0], &ready, 1) != 1)
			_exit(1);
		void *extra = mmap(NULL, 1152 * MIB, PROT_READ, MAP_ANON | MAP_PRIVATE, -1, 0);
		_exit(extra == MAP_FAILED && errno == ENOMEM ? 0 : 1);
	}
	close(release[0]);
	if (child == -1) {
		close(release[1]);
		return 0;
	}
	void *held = mmap(NULL, 1152 * MIB, PROT_READ, MAP_ANON | MAP_PRIVATE, -1, 0);
	int signaled = held != MAP_FAILED && write(release[1], "x", 1) == 1;
	close(release[1]);
	int status;
	int limited = waitpid(child, &status, 0) == child && WIFEXITED(status) &&
	    WEXITSTATUS(status) == 0;
	limited = signaled && limited && check_responsiveness("memory-limit-hit");
	if (held != MAP_FAILED)
		munmap(held, 1152 * MIB);
	return limited;
}

static int
check_swap_limit(void)
{
	void *held = mmap(NULL, 768 * MIB, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0);
	if (held == MAP_FAILED) {
		perror("Reserve swap below the jail limit");
		return 0;
	}
	/* Writable anonymous memory reserves swap before any pages are touched. */
	void *extra = mmap(NULL, 384 * MIB, PROT_READ, MAP_ANON | MAP_PRIVATE, -1, 0);
	int ok = 0;
	if (extra == MAP_FAILED) {
		perror("Map virtual space for swap reservation check");
	} else {
		int result = mprotect(extra, 384 * MIB, PROT_READ | PROT_WRITE);
		if (result == -1 && errno == ENOMEM)
			ok = check_responsiveness("swap-limit-hit");
		else if (result == 0)
			fputs("Swap reservation above the jail limit succeeded\n", stderr);
		else
			perror("Reserve swap above the jail limit");
		munmap(extra, 384 * MIB);
	}
	munmap(held, 768 * MIB);
	return ok;
}

static void
fault_resident_pages(void)
{
	size_t page = (size_t)sysconf(_SC_PAGESIZE);
	volatile unsigned char *heap = mmap(NULL, 896 * MIB, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0);
	if (heap == MAP_FAILED) {
		perror("Allocate anonymous resident memory");
		_exit(1);
	}
	for (size_t offset = 0; offset < 896 * MIB; offset += page)
		heap[offset] = 1;

	/* Fault 256 MiB of file mappings without reserving more swap or disk. */
	int fd = open("resident-probe", O_CREAT | O_EXCL | O_RDWR, 0600);
	if (fd == -1 || unlink("resident-probe") == -1 || ftruncate(fd, 16 * MIB) == -1) {
		perror("Create file for resident mappings");
		_exit(1);
	}
	void *mappings[16];
	for (size_t i = 0; i < sizeof(mappings) / sizeof(mappings[0]); i++) {
		mappings[i] = mmap(NULL, 16 * MIB, PROT_READ, MAP_SHARED, fd, 0);
		if (mappings[i] == MAP_FAILED) {
			perror("Map resident file");
			_exit(1);
		}
		const volatile unsigned char *mapped = mappings[i];
		for (size_t offset = 0; offset < 16 * MIB; offset += page)
			(void)mapped[offset];
	}
	close(fd);
	sleep(8);
	_exit(1);
}

static int
check_disk_limit(void)
{
	unsigned char data[65536];
	int fd = open("pressure", O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd == -1)
		return 0;
	int failure = 0;
	for (size_t bytes = 0; bytes < 64 * MIB; bytes += sizeof(data)) {
		arc4random_buf(data, sizeof(data));
		if (write(fd, data, sizeof(data)) != (ssize_t)sizeof(data) || fsync(fd) == -1) {
			failure = errno;
			break;
		}
	}
	int limited = (failure == EDQUOT || failure == ENOSPC) &&
	    check_responsiveness("disk-limit-hit");
	close(fd);
	unlink("pressure");
	return limited;
}

static double
seconds(struct timeval value)
{
	return value.tv_sec + value.tv_usec / 1000000.0;
}

static int
check_cpu_limit(void)
{
	pid_t workers[2];
	struct timespec started, now;
	clock_gettime(CLOCK_MONOTONIC, &started);
	for (size_t i = 0; i < sizeof(workers) / sizeof(workers[0]); i++) {
		workers[i] = fork();
		if (workers[i] == -1)
			return 0;
		if (workers[i] == 0) {
			do {
				clock_gettime(CLOCK_MONOTONIC, &now);
			} while (now.tv_sec - started.tv_sec < 20);
			_exit(0);
		}
	}
	puts("cpu-pressure-ready");
	fflush(stdout);
	double cpu = 0;
	for (size_t i = 0; i < sizeof(workers) / sizeof(workers[0]); i++) {
		struct rusage usage;
		int status;
		if (wait4(workers[i], &status, 0, &usage) == -1 ||
		    !WIFEXITED(status) || WEXITSTATUS(status) != 0)
			return 0;
		cpu += seconds(usage.ru_utime) + seconds(usage.ru_stime);
	}
	printf("combined CPU seconds over 20 wall seconds = %.2f\n", cpu);
	return cpu > 1.0 && cpu < 18.0;
}

int
main(void)
{
	if (access("resident-only", F_OK) == 0) {
		if (!check_responsiveness("resident-pressure-ready"))
			return 5;
		fault_resident_pages();
	}
	if (!check_process_limit()) {
		fputs("Process limit was not enforced\n", stderr);
		return 1;
	}
	if (!check_memory_limit()) {
		fputs("Aggregate virtual memory limit was not enforced\n", stderr);
		return 2;
	}
	if (!check_disk_limit()) {
		fputs("Disk quota was not enforced\n", stderr);
		return 3;
	}
	if (!check_cpu_limit())
		return 4;
	return check_swap_limit() ? 0 : 6;
}
