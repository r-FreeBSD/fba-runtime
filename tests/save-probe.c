/* Synthetic jailed Save As client; host paths are never protocol inputs. */
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/un.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
line(int fd, const char *expected)
{
	for (size_t i = 0; expected[i]; i++) {
		char byte;
		if (read(fd, &byte, 1) != 1 || byte != expected[i]) return -1;
	}
	return 0;
}

#ifdef FBA_BROKER_PRESSURE
static int
start_save(const struct sockaddr_un *address)
{
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd == -1)
		return -1;
	if (connect(fd, (const struct sockaddr *)address, sizeof(*address)) == 0 &&
	    write(fd, "SAVE\n", 5) == 5 && line(fd, "READY\n") == 0)
		return fd;
	close(fd);
	return -1;
}

static int
test_save_pressure(const struct sockaddr_un *address)
{
	const char *const rejected[] = { "67108865\n", "67108864\npartial" };
	for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); i++) {
		int fd = start_save(address);
		if (fd == -1)
			return -1;
		size_t length = strlen(rejected[i]);
		int ok = write(fd, rejected[i], length) == (ssize_t)length &&
		    line(fd, "ERROR\n") == 0;
		close(fd);
		if (!ok)
			return -1;
	}
	int fd = start_save(address);
	if (fd == -1)
		return -1;
	/* Reuse one buffer so the upload measures the host broker's memory use. */
	static const char block[65536];
	int ok = write(fd, "67108864\n", 9) == 9;
	for (size_t i = 0; ok && i < 1024; i++)
		ok = write(fd, block, sizeof(block)) == sizeof(block);
	ok = ok && write(fd, "COMMIT\n", 7) == 7 && line(fd, "SAVED\n") == 0;
	close(fd);
	return ok ? 0 : -1;
}
#endif

int
main(void)
{
	int jailed = 0;
	size_t length = sizeof(jailed);
	if (getuid() == 0 || sysctlbyname("security.jail.jailed", &jailed, &length, NULL, 0) || jailed != 1)
		return 1;
	if (access(FBA_HOST_FILE, F_OK) == 0) return 2;
	const char *path = getenv("FBA_SAVE_PORTAL_SOCKET");
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return 3;
	struct sockaddr_un address = { .sun_family = AF_UNIX };
	strlcpy(address.sun_path, "/.fba-session/save-portal", sizeof(address.sun_path));
	if (!path || !*path) {
		int result = connect(fd, (struct sockaddr *)&address, sizeof(address));
		close(fd);
		if (result == 0) return 4;
		puts("save=denied jailed=1 host-folder=hidden");
		return 0;
	}
	if (strcmp(path, address.sun_path)) return 5;
#ifdef FBA_BROKER_PRESSURE
	if (test_save_pressure(&address) == -1) return 8;
#endif
	if (connect(fd, (struct sockaddr *)&address, sizeof(address))) return 5;
	if (write(fd, "SAVE\n", 5) != 5 || line(fd, "READY\n")) return 6;
	const char upload[] = "22\nsynthetic jail export\nCOMMIT\n";
	if (write(fd, upload, sizeof(upload) - 1) != (ssize_t)sizeof(upload) - 1 || line(fd, "SAVED\n")) return 7;
	close(fd);
	puts("save=confirmed jailed=1 host-folder=hidden");
	return 0;
}
