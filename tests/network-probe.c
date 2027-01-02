#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
connect_to(const char *ip, unsigned port)
{
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
	if (fd == -1)
		return 0;
	struct sockaddr_in address = { .sin_len = sizeof(address), .sin_family = AF_INET,
	    .sin_port = htons(port) };
	inet_pton(AF_INET, ip, &address.sin_addr);
	int result = connect(fd, (struct sockaddr *)&address, sizeof(address));
	if (result == -1 && errno == EINPROGRESS) {
		struct pollfd ready = { .fd = fd, .events = POLLOUT };
		int error = -1;
		socklen_t size = sizeof(error);
		result = poll(&ready, 1, 1500) == 1 &&
		    getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0 ? 0 : -1;
	}
	close(fd);
	return result == 0;
}

int
main(void)
{
	const char *permission = getenv("FBA_NETWORK");
	if (getuid() == 0 || !permission)
		return 1;
#ifdef FBA_TEST_TOGGLE_NETWORK
	if (!strcmp(permission, "none")) {
		if (connect_to("1.1.1.1", 443))
			return 6;
		puts("public-tcp=denied by app permission");
		return 0;
	}
#endif
	if (strcmp(permission, "internet"))
		return 1;
	struct addrinfo *addresses = NULL;
	if (getaddrinfo("example.com", "443", NULL, &addresses) != 0)
		return 2;
	freeaddrinfo(addresses);
	if (!connect_to("1.1.1.1", 443))
		return 3;
#ifdef TEST_HOST
	if (connect_to(TEST_HOST, TEST_HOST_PORT))
		return 7;
#endif
	if (connect_to("10.253.0.1", 22) || connect_to("192.168.122.1", 22) ||
	    connect_to("169.254.169.254", 80))
		return 4;
	int fd = socket(AF_INET6, SOCK_STREAM, 0);
	struct sockaddr_in6 v6 = { .sin6_len = sizeof(v6), .sin6_family = AF_INET6,
	    .sin6_port = htons(443) };
	inet_pton(AF_INET6, "2606:4700:4700::1111", &v6.sin6_addr);
	if (fd != -1 && connect(fd, (struct sockaddr *)&v6, sizeof(v6)) == 0)
		return 5;
	if (fd != -1)
		close(fd);
	puts("dns=ok public-tcp=ok host-private-metadata=denied ipv6=denied");
	fflush(stdout);
#ifdef FBA_TEST_SLEEP
	for (;;)
		pause();
#endif
	return 0;
}
