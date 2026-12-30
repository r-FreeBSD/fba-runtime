#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#ifndef TEST_DNS
#define TEST_DNS "192.168.122.1"
#endif

static int connect_test(int type, const char *ip, unsigned port)
{
	int fd = socket(AF_INET, type | SOCK_NONBLOCK, 0);
	if (fd == -1) return 0;
	struct sockaddr_in address = { .sin_len = sizeof(address), .sin_family = AF_INET,
		.sin_port = htons(port) };
	inet_pton(AF_INET, ip, &address.sin_addr);
	int result = connect(fd, (struct sockaddr *)&address, sizeof(address));
	struct pollfd ready = { .fd = fd, .events = POLLOUT };
	int error = -1;
	socklen_t length = sizeof(error);
	int ok = result == 0 || (errno == EINPROGRESS && poll(&ready, 1, 1800) == 1 &&
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) == 0 && error == 0);
	if (ok && type == SOCK_DGRAM) {
		const unsigned char query[] = { 0x4f,0x42,1,0,0,1,0,0,0,0,0,0,
			7,'e','x','a','m','p','l','e',3,'c','o','m',0,0,1,0,1 };
		unsigned char response[512];
		ready.events = POLLIN;
		ok = send(fd, query, sizeof(query), 0) == sizeof(query) && poll(&ready, 1, 1800) == 1 &&
			recv(fd, response, sizeof(response), 0) >= 12 && response[0] == 0x4f && response[1] == 0x42;
	}
	close(fd);
	return ok;
}

int main(void)
{
	int tcp = connect_test(SOCK_STREAM, "1.1.1.1", 443);
	int udp = connect_test(SOCK_DGRAM, TEST_DNS, 53);
	printf("tcp=%d dns-udp=%d\n", tcp, udp);
	return 0;
}
