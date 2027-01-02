/* User-mode IPv4 egress. The only input from the app is its private TAP. */
#define USER_NETWORK_LEASE (-2)
#define USER_NETWORK_FDS 256

static int
host_pf_active(void)
{
	int fd = open("/dev/pf", O_RDONLY | O_CLOEXEC);
	if (fd == -1)
		return errno == ENOENT ? 0 : -1;
	close(fd);
	char output[16], *args[] = { "/sbin/pfctl", "-s", "info", NULL };
	/* The status text can include many counters. */
	char status[16384];
	if (!capture_command(args, status, sizeof(status)) ||
	    sscanf(status, "Status: %15s", output) != 1)
		return -1;
	if (!strcmp(output, "Disabled")) return 0;
	if (!strcmp(output, "Enabled")) return 1;
	return -1;
}

static bool
firewall_sysctl_active(const char *name)
{
	int value;
	size_t length = sizeof(value);
	if (sysctlbyname(name, &value, &length, NULL, 0) == -1)
		return errno != ENOENT;
	return length != sizeof(value) || value != 0;
}

/* Leave filtering policies expressed in terms of jail traffic on their native path. */
static bool
host_has_other_firewall(void)
{
	struct stat st;
	return firewall_sysctl_active("net.inet.ip.fw.enable") ||
	    firewall_sysctl_active("net.link.ether.ipfw") ||
	    lstat("/dev/ipf", &st) == 0 || errno != ENOENT;
}

enum { NETWORK_TAP, NETWORK_ROUTE, NETWORK_FIXED_FDS };

typedef struct {
	struct pollfd fds[USER_NETWORK_FDS + NETWORK_FIXED_FDS];
	nfds_t count;
} NetworkPoll;

static slirp_ssize_t
network_send(const void *frame, size_t size, void *opaque)
{
	NetworkPoll *polling = opaque;
	ssize_t written = write(polling->fds[NETWORK_TAP].fd, frame, size);
	return written == -1 && (errno == EAGAIN || errno == ENOBUFS) ? (ssize_t)size : written;
}

static void
network_poll_registration(int fd, void *opaque)
{
	/* pollfd entries are rebuilt by libslirp for each iteration. */
	(void)fd;
	(void)opaque;
}

static void
network_notify(void *opaque)
{
	(void)opaque;
}

static void
network_guest_error(const char *message, void *opaque)
{
	(void)message;
	(void)opaque;
}

static int64_t
network_clock(void *opaque)
{
	(void)opaque;
	struct timespec now;
	if (clock_gettime(CLOCK_MONOTONIC, &now) == -1)
		_exit(EX_OSERR);
	return (int64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

static int
network_add_poll(slirp_os_socket fd, int events, void *opaque)
{
	NetworkPoll *polling = opaque;
	if (polling->count == sizeof(polling->fds) / sizeof(polling->fds[0]))
		_exit(EX_OSERR);
	short flags = 0;
	if (events & SLIRP_POLL_IN) flags |= POLLIN;
	if (events & SLIRP_POLL_OUT) flags |= POLLOUT;
	if (events & SLIRP_POLL_PRI) flags |= POLLPRI;
	nfds_t index = polling->count++;
	polling->fds[index] = (struct pollfd){ .fd = fd, .events = flags };
	return (int)index;
}

static int
network_poll_events(int index, void *opaque)
{
	NetworkPoll *polling = opaque;
	if (index < NETWORK_FIXED_FDS || (nfds_t)index >= polling->count)
		return SLIRP_POLL_ERR;
	short flags = polling->fds[index].revents;
	int events = 0;
	if (flags & POLLIN) events |= SLIRP_POLL_IN;
	if (flags & POLLOUT) events |= SLIRP_POLL_OUT;
	if (flags & POLLPRI) events |= SLIRP_POLL_PRI;
	if (flags & (POLLERR | POLLNVAL)) events |= SLIRP_POLL_ERR;
	if (flags & POLLHUP) events |= SLIRP_POLL_HUP;
	return events;
}

static bool
public_ipv4(uint32_t ip)
{
	return (ip >> 24) != 0 && (ip >> 24) != 10 && (ip >> 22) != (0x64400000U >> 22) &&
	    (ip >> 24) != 127 && (ip >> 16) != 0xa9fe && (ip >> 20) != 0xac1 &&
	    (ip >> 8) != 0xc00000 && (ip >> 8) != 0xc00002 && (ip >> 16) != 0xc0a8 &&
	    (ip >> 17) != (0xc6120000U >> 17) && (ip >> 8) != 0xc63364 &&
	    (ip >> 8) != 0xcb0071 && ip < 0xe0000000U;
}

static bool
remote_ipv4(struct in_addr ip, const struct ifaddrs *interfaces)
{
	for (const struct ifaddrs *iface = interfaces; iface; iface = iface->ifa_next)
		if (iface->ifa_addr && iface->ifa_addr->sa_family == AF_INET &&
		    ((const struct sockaddr_in *)iface->ifa_addr)->sin_addr.s_addr == ip.s_addr)
			return false;
	return true;
}

/* A route message invalidates the host-address snapshot. Bound the drain under churn. */
static bool
drain_routes(int route)
{
	char message[256];
	for (unsigned i = 0; i < 32; i++) {
		ssize_t amount = recv(route, message, sizeof(message), 0);
		if (amount == -1 && (errno == EAGAIN || errno == EWOULDBLOCK))
			return true;
		if (amount <= 0 && !(amount == -1 && errno == EINTR))
			return false;
	}
	return true;
}

static bool
network_frame_allowed(const unsigned char *frame, size_t size, const SlirpConfig *config,
    struct in_addr dns, const struct ifaddrs *interfaces)
{
	/* Untagged Ethernet, ARP or IPv4 with no options or fragments. */
	if (size < 14 || frame[12] != 8)
		return false;
	if (frame[13] == 6)
		return size >= 42;
	if (frame[13] != 0 || size < 42 || frame[14] != 0x45 || (frame[20] & 0xbf) || frame[21])
		return false;
	unsigned length = (unsigned)frame[16] * 256U + frame[17];
	unsigned protocol = frame[23];
	if (length > size - 14 || (protocol == IPPROTO_TCP ? length < 40 :
	    (protocol != IPPROTO_UDP || length < 28)))
		return false;
	/* Check the transport's declared length before passing the frame to libslirp. */
	unsigned transport = protocol == IPPROTO_TCP ? (unsigned)(frame[46] >> 4) * 4U :
	    (unsigned)frame[38] * 256U + frame[39];
	if (protocol == IPPROTO_TCP ? transport < 20 || transport > length - 20 :
	    transport != length - 20)
		return false;
	struct in_addr source, destination;
	memcpy(&source, frame + 26, sizeof(source));
	memcpy(&destination, frame + 30, sizeof(destination));
	if (source.s_addr != config->vdhcp_start.s_addr)
		return false;
	bool resolver = destination.s_addr == dns.s_addr && frame[36] == 0 && frame[37] == 53;
	/* Allow only the configured resolver on port 53, and no local host services. */
	return resolver || (public_ipv4(ntohl(destination.s_addr)) && remote_ipv4(destination, interfaces));
}

static _Noreturn void
run_user_network(int tap, int ready, const AppNetwork *net, const struct passwd *pw, pid_t parent)
{
	struct stat st;
	const struct rlimit files = { USER_NETWORK_FDS, USER_NETWORK_FDS }, core = { 0, 0 };
	int death_signal = SIGKILL, trace = PROC_TRACE_CTL_DISABLE;
	if (dup2(tap, STDIN_FILENO) == -1 || dup2(ready, STDOUT_FILENO) == -1)
		_exit(EX_OSERR);
	closefrom(2);
	if (lstat("/var/empty", &st) == -1 || !S_ISDIR(st.st_mode) || st.st_uid != 0 ||
	    (st.st_mode & 022) || initgroups(pw->pw_name, pw->pw_gid) == -1 ||
	    chroot("/var/empty") == -1 || chdir("/") == -1 ||
	    setgid(pw->pw_gid) == -1 || setuid(pw->pw_uid) == -1 ||
	    setrlimit(RLIMIT_NOFILE, &files) == -1 || setrlimit(RLIMIT_CORE, &core) == -1 ||
	    procctl(P_PID, 0, PROC_TRACE_CTL, &trace) == -1 ||
	    procctl(P_PID, 0, PROC_PDEATHSIG_CTL, &death_signal) == -1 || getppid() != parent)
		_exit(EX_OSERR);

	SlirpConfig config = {
		.version = 6, .in_enabled = true, .disable_host_loopback = true,
		.disable_dns = true, .disable_dhcp = true,
	};
	struct in_addr dns;
	inet_pton(AF_INET, net->guest_address, &config.vdhcp_start);
	inet_pton(AF_INET, net->gateway, &config.vhost);
	inet_pton(AF_INET, net->dns, &dns);
	config.vnetmask.s_addr = htonl(0xfffffffcU);
	config.vnetwork.s_addr = config.vhost.s_addr & config.vnetmask.s_addr;
	config.vnameserver = config.vhost;
	int route = socket(PF_ROUTE, SOCK_RAW | SOCK_NONBLOCK, AF_UNSPEC);
	struct ifaddrs *interfaces;
	if (route == -1 || shutdown(route, SHUT_WR) == -1 || getifaddrs(&interfaces) == -1)
		_exit(EX_OSERR);
	int64_t refreshed = network_clock(NULL);
	NetworkPoll polling = { .fds = {
	    [NETWORK_TAP] = { .fd = STDIN_FILENO, .events = POLLIN },
	    [NETWORK_ROUTE] = { .fd = route, .events = POLLIN },
	} };
	const SlirpCb callbacks = {
		.send_packet = network_send, .clock_get_ns = network_clock,
		.register_poll_socket = network_poll_registration, .unregister_poll_socket = network_poll_registration,
		.notify = network_notify, .guest_error = network_guest_error,
	};
	Slirp *slirp = slirp_new(&config, &callbacks, &polling);
	if (!slirp || write(STDOUT_FILENO, "1", 1) != 1)
		_exit(EX_OSERR);
	close(STDOUT_FILENO);

	for (;;) {
		uint32_t timeout = 1000;
		polling.count = NETWORK_FIXED_FDS;
		slirp_pollfds_fill_socket(slirp, &timeout, network_add_poll, &polling);
		int n = poll(polling.fds, polling.count, (int)timeout);
		if (n < 0 && errno != EINTR)
			break;
		short route_events = n > 0 ? polling.fds[NETWORK_ROUTE].revents : 0;
		if (route_events & (POLLERR | POLLHUP | POLLNVAL))
			break;
		int64_t now = network_clock(NULL);
		/* Periodic refresh also covers notifications dropped by the kernel. */
		if ((route_events & POLLIN) || now - refreshed >= 1000000000) {
			struct ifaddrs *current;
			if (!drain_routes(route) || getifaddrs(&current) == -1)
				break;
			freeifaddrs(interfaces);
			interfaces = current;
			refreshed = now;
		}
		slirp_pollfds_poll(slirp, n < 0, network_poll_events, &polling);
		if (n <= 0)
			continue;
		if (polling.fds[NETWORK_TAP].revents & (POLLERR | POLLHUP | POLLNVAL))
			break;
		if (polling.fds[NETWORK_TAP].revents & POLLIN) {
			unsigned char frame[2048];
			ssize_t size = read(STDIN_FILENO, frame, sizeof(frame));
			if (size == 0 || (size < 0 && errno != EINTR && errno != EAGAIN))
				break;
			if (size > 0 && network_frame_allowed(frame, (size_t)size, &config, dns, interfaces))
				slirp_input(slirp, frame, (int)size);
		}
	}
	freeifaddrs(interfaces);
	close(route);
	slirp_cleanup(slirp);
	_exit(EX_OSERR);
}

static bool
start_user_network(AppNetwork *net, const struct passwd *pw)
{
	int ready[2];
	if (pipe2(ready, O_CLOEXEC) == -1)
		return false;
	pid_t parent = getpid();
	net->broker = fork();
	if (net->broker == 0) {
		close(ready[0]);
		run_user_network(net->tap_fd, ready[1], net, pw, parent);
	}
	close(ready[1]);
	struct pollfd status = { .fd = ready[0], .events = POLLIN };
	char byte;
	bool ok = net->broker > 0 && poll(&status, 1, 3000) == 1 &&
	    read(ready[0], &byte, 1) == 1 && byte == '1';
	close(ready[0]);
	close(net->tap_fd);
	net->tap_fd = -1;
	return ok;
}
