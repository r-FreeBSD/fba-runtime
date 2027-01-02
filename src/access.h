/* Privileged host operations; no executable from an app image is run here. */
#define FBA_SUBNET 0x0afd0000U /* 10.253.0.0/24, one /30 for each running online app */
#define FBA_SUBNET_MASK 0xffffff00U
#define FBA_LEASES 64
#define MAX_PF_OUTPUT (8U * 1024 * 1024)

typedef struct {
	char host[IFNAMSIZ], guest[IFNAMSIZ], anchor[160], label[160], dns[INET_ADDRSTRLEN];
	char gateway[INET_ADDRSTRLEN], guest_address[INET_ADDRSTRLEN];
	int lease, lease_lock, tap_fd;
	pid_t broker;
	bool rules, moved;
} AppNetwork;

static bool
capture_command(char *const argv[], char *out, size_t size)
{
	FILE *file = tmpfile();
	if (file == NULL)
		return false;
	pid_t pid = fork();
	if (pid == 0) {
		if (dup2(fileno(file), STDOUT_FILENO) == -1)
			_exit(127);
		closefrom(3);
		char *env[] = { "PATH=/sbin:/usr/sbin:/bin:/usr/bin", "LANG=C", NULL };
		execve(argv[0], argv, env);
		_exit(127);
	}
	bool ok = pid > 0 && wait_child(pid) == 0;
	struct stat st;
	if (!ok || fstat(fileno(file), &st) == -1 || st.st_size < 0 || (uint64_t)st.st_size >= size) {
		fclose(file);
		return false;
	}
	ssize_t n = pread(fileno(file), out, (size_t)st.st_size, 0);
	ok = n == st.st_size;
	if (ok)
		out[n] = '\0';
	fclose(file);
	return ok;
}

static void
network_addresses(AppNetwork *net, int lease)
{
	struct in_addr gateway = { htonl(FBA_SUBNET + 4U * (unsigned)lease + 1) };
	struct in_addr guest = { htonl(FBA_SUBNET + 4U * (unsigned)lease + 2) };
	inet_ntop(AF_INET, &gateway, net->gateway, sizeof(net->gateway));
	inet_ntop(AF_INET, &guest, net->guest_address, sizeof(net->guest_address));
	net->lease = lease;
}

/* The lock is held while the app runs, so its addresses belong to one app. */
static bool
network_lease(AppNetwork *net, int lease)
{
	char name[32];
	snprintf(name, sizeof(name), "network-%d", lease);
	int fd = open_lock(name, LOCK_EX | LOCK_NB);
	if (fd == -1)
		return false;
	net->lease_lock = fd;
	network_addresses(net, lease);
	return true;
}

/* Inspect canonical pfctl output, never edit or reinterpret the host policy. */
static bool
host_filter_compatible(char *rules)
{
	bool hook = false, default_deny = false;
	char *line, *cursor = rules;
	while ((line = strsep(&cursor, "\n")) != NULL) {
		bool root = *line && !isspace((unsigned char)*line);
		while (isspace((unsigned char)*line)) line++;
		if (root && (!strcmp(line, "block drop all") || !strcmp(line, "block return all"))) default_deny = true;
		if (root && !strcmp(line, "anchor \"fba/*\" all {")) {
			if (!default_deny) return false;
			hook = true;
		} else if (!hook && !strncmp(line, "anchor ", 7)) return false;
		bool quoted = false, escaped = false;
		for (char *p = line; *p; p++) {
			char c = *p;
			if (c == '"' && !escaped) { quoted = !quoted; *p = ' '; }
			else if (quoted) *p = ' ';
			escaped = quoted && c == '\\' && !escaped;
		}
		if (quoted || strstr(line, " user ") || strstr(line, " group ")) return false;
		if (!strncmp(line, "pass ", 5)) {
			char *options = strstr(line, "keep state ("), *end, *option;
			if (!hook || !options || !(end = strchr(options, ')'))) return false;
			*end = '\0';
			options += strlen("keep state (");
			bool bound = false;
			while ((option = strsep(&options, ",")) != NULL) {
				while (isspace((unsigned char)*option)) option++;
				end = option + strlen(option);
				while (end > option && isspace((unsigned char)end[-1])) *--end = '\0';
				if (!strcmp(option, "if-bound")) bound = true;
			}
			if (!bound) return false;
		}
	}
	return hook && default_deny;
}

static bool
reserved_state_exists(const char *states, const char *guest)
{
	const char *p = states;
	while ((p = strstr(p, guest)) != NULL) {
		char end = p[strlen(guest)];
		if ((p == states || (!isdigit((unsigned char)p[-1]) && p[-1] != '.')) &&
			!isdigit((unsigned char)end) && end != '.') return true;
		p += strlen(guest);
	}
	return false;
}

static bool
host_policy_compatible(char *output)
{
	char *filter[] = { "/sbin/pfctl", "-a", "*", "-sr", NULL };
	char *nat[] = { "/sbin/pfctl", "-a", "*", "-sn", NULL };
	bool read = capture_command(nat, output, MAX_PF_OUTPUT);
	bool compatible = read && strstr(output, " pass ") == NULL;
	read = read && capture_command(filter, output, MAX_PF_OUTPUT);
	if (!read) {
		fprintf(stderr, "Could not read the host PF policy\n");
		return false;
	}
	if (!compatible || !host_filter_compatible(output)) {
		fprintf(stderr, "Host PF policy requires default deny, the non-quick fba/* hook before passes, interface-bound states, no user/group or translation-pass rules; see NETWORK.md\n");
		return false;
	}
	return true;
}

/* Return 1 if the app's anchor holds anything, 0 if not, or -1 if PF cannot say. */
static int
anchor_occupied(const char *jailname)
{
	char output[65536], anchor[160], *save;
	snprintf(anchor, sizeof(anchor), "fba/%s", jailname);
	char *children[] = { "/sbin/pfctl", "-a", "fba", "-s", "Anchors", NULL };
	if (!capture_command(children, output, sizeof(output)))
		return -1;
	bool present = false;
	for (char *line = strtok_r(output, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		while (isspace((unsigned char)*line))
			line++;
		if (!strcmp(line, jailname) || !strcmp(line, anchor))
			present = true;
	}
	if (!present)
		return 0;
	char *existing[] = { "/sbin/pfctl", "-a", anchor, "-sr", NULL };
	char *existing_nat[] = { "/sbin/pfctl", "-a", anchor, "-sn", NULL };
	char *existing_tables[] = { "/sbin/pfctl", "-a", anchor, "-sTables", NULL };
	return !capture_command(existing, output, sizeof(output)) || output[0] ||
	    !capture_command(existing_nat, output, sizeof(output)) || output[0] ||
	    !capture_command(existing_tables, output, sizeof(output)) || output[0];
}

/* Leave a conflicting address alone: it may belong to the host or a crashed app. */
static bool
address_available(const AppNetwork *net, const struct ifaddrs *addresses, const char *states)
{
	char output[4096];
	uint32_t guest = FBA_SUBNET + 4U * (unsigned)net->lease + 2;
	if (reserved_state_exists(states, net->guest_address))
		return false;
	for (const struct ifaddrs *a = addresses; a; a = a->ifa_next) {
		if (a->ifa_addr && a->ifa_addr->sa_family == AF_INET) {
			uint32_t ip = ntohl(((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr);
			uint32_t mask = a->ifa_netmask ? ntohl(((struct sockaddr_in *)a->ifa_netmask)->sin_addr.s_addr) : UINT32_MAX;
			if ((ip & mask) == (guest & mask))
				return false;
		}
	}
	char *route[] = { "/sbin/route", "-n", "get", (char *)net->guest_address, NULL };
	return capture_command(route, output, sizeof(output)) &&
	    strstr(output, "destination: 0.0.0.0\n") != NULL;
}

static bool
choose_address(AppNetwork *net, char *output)
{
	char *states[] = { "/sbin/pfctl", "-ss", NULL };
	struct ifaddrs *addresses;
	bool recorded[FBA_LEASES] = { false };
	if (!read_recorded_leases(recorded))
		return false;
	if (!capture_command(states, output, MAX_PF_OUTPUT)) {
		fprintf(stderr, "Could not read the host PF states\n");
		return false;
	}
	if (getifaddrs(&addresses) == -1)
		return false;
	bool found = false;
	for (int i = 0; i < FBA_LEASES && !found; i++) {
		if (recorded[i] || !network_lease(net, i))
			continue;
		found = address_available(net, addresses, output);
		if (!found) {
			close(net->lease_lock);
			net->lease_lock = 0;
		}
	}
	freeifaddrs(addresses);
	if (!found)
		fprintf(stderr, "No free app address. Reserve 10.253.0.0/24 for FBA, with no other interfaces, routes or stale states, or close another online app (limit %d)\n", FBA_LEASES);
	return found;
}

static bool
inspect_network(AppNetwork *net, const char *jailname, char *output)
{
	int forwarding = 0;
	size_t len = sizeof(forwarding);
	char *status[] = { "/sbin/pfctl", "-s", "info", NULL };
	char *filter[] = { "/sbin/pfctl", "-sr", NULL };
	char *nat[] = { "/sbin/pfctl", "-sn", NULL };
	if (sysctlbyname("net.inet.ip.forwarding", &forwarding, &len, NULL, 0) == -1 ||
	    forwarding != 1 || !capture_command(status, output, MAX_PF_OUTPUT) ||
	    strncmp(output, "Status: Enabled", 15) != 0 ||
	    !capture_command(filter, output, MAX_PF_OUTPUT) ||
	    strstr(output, "anchor \"fba/*\" all\n") == NULL ||
	    !capture_command(nat, output, MAX_PF_OUTPUT) ||
	    strstr(output, "nat-anchor \"fba/*\" all\n") == NULL) {
		fprintf(stderr, "Internet permission requires enabled PF, forwarding, and administrator-installed fba/* hooks; see NETWORK.md\n");
		return false;
	}
	int occupied = anchor_occupied(jailname);
	if (occupied == 1)
		fprintf(stderr, "An FBA network anchor is already occupied; administrator recovery required\n");
	else if (occupied == -1)
		fprintf(stderr, "Could not read the FBA network anchors\n");
	return occupied == 0 && host_policy_compatible(output) && choose_address(net, output);
}

/*
 * PF has one global rule-loading ticket, and listing anchors fails if one goes
 * away meanwhile. FBA processes therefore take turns; the lock is brief.
 */
static int
lock_pf(void)
{
	return open_lock("pf", LOCK_EX);
}

#include "user-network.h"

static bool
network_preflight(AppNetwork *net, const char *jailname, const char *id)
{
	snprintf(net->anchor, sizeof(net->anchor), "fba/%s", jailname);
	/* Unpredictable tags classify only this run's traffic. */
	unsigned long long nonce[2];
	arc4random_buf(nonce, sizeof(nonce));
	snprintf(net->label, sizeof(net->label), "fba_%016llx%016llx", nonce[0], nonce[1]);
	FILE *resolver = fopen("/etc/resolv.conf", "r");
	if (resolver == NULL)
		return false;
	char line[1024], address[64];
	struct in_addr ip;
	while (fgets(line, sizeof(line), resolver)) {
		if (sscanf(line, " nameserver %63s", address) != 1 || inet_pton(AF_INET, address, &ip) != 1)
			continue;
		uint32_t host = ntohl(ip.s_addr);
		if ((host >> 24) == 127 || host == 0 || host >= 0xe0000000U ||
		    (host & FBA_SUBNET_MASK) == FBA_SUBNET)
			continue;
		inet_ntop(AF_INET, &ip, net->dns, sizeof(net->dns));
		break;
	}
	fclose(resolver);
	if (!net->dns[0]) {
		fprintf(stderr, "Internet permission requires a non-loopback IPv4 nameserver in host resolv.conf\n");
		return false;
	}
	int pf = host_pf_active();
	if (pf < 0 || (pf == 0 && host_has_other_firewall())) {
		fprintf(stderr, "Could not qualify the host firewall for FBA Internet access; see NETWORK.md\n");
		return false;
	}
	if (pf == 0) {
		/* These addresses exist only inside this app's jail and broker. */
		network_addresses(net, 0);
		net->lease = USER_NETWORK_LEASE;
		return record_session(jailname, id, net->lease, NETWORK_RESERVED, false);
	}
	char *output = malloc(MAX_PF_OUTPUT);
	int lock = lock_pf();
	bool ok = output != NULL && lock != -1 && inspect_network(net, jailname, output) &&
	    record_session(jailname, id, net->lease, NETWORK_RESERVED, false);
	if (!ok && net->lease_lock > 0) {
		close(net->lease_lock);
		net->lease_lock = 0;
	}
	if (lock != -1)
		close(lock);
	free(output);
	return ok;
}

static bool
write_network_resolver(const AppNetwork *net, const char *root)
{
	char etc[PATH_MAX], path[PATH_MAX];
	struct stat st;
	if (snprintf(etc, sizeof(etc), "%s/etc", root) >= (int)sizeof(etc) ||
	    !ensure_directory(etc, 0755) ||
	    snprintf(path, sizeof(path), "%s/resolv.conf", etc) >= (int)sizeof(path))
		return false;
	if (lstat(path, &st) == 0 && (!S_ISREG(st.st_mode) || st.st_uid != 0 || st.st_nlink != 1))
		return false;
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
	if (fd == -1)
		return false;
	bool ok = fchmod(fd, 0644) == 0 && dprintf(fd, "nameserver %s\n", net->dns) > 0;
	if (close(fd) == -1)
		ok = false;
	return ok;
}

static bool
prepare_user_tap(AppNetwork *net, const char *jailname, const char *id)
{
	char *load[] = { "/sbin/kldload", "-n", "if_tuntap", NULL };
	if (run_command(load[0], load, NULL) != 0)
		return false;
	int control = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (control == -1)
		return false;
	struct ifreq request = { 0 };
	strlcpy(request.ifr_name, "tap", sizeof(request.ifr_name));
	bool created = record_session(jailname, id, net->lease, NETWORK_CREATING, false) &&
	    ioctl(control, SIOCIFCREATE2, &request) == 0;
	close(control);
	if (!created)
		return false;
	strlcpy(net->host, request.ifr_name, sizeof(net->host));
	strlcpy(net->guest, net->host, sizeof(net->guest));
	char marker[160], device[sizeof(net->host) + sizeof("/dev/")];
	snprintf(marker, sizeof(marker), "fba:%s", jailname);
	snprintf(device, sizeof(device), "/dev/%s", net->host);
	char *describe[] = { "/sbin/ifconfig", net->host, "description", marker, NULL };
	if (run_command(describe[0], describe, NULL) != 0 ||
	    !record_session(jailname, id, net->lease, NETWORK_TAGGED, false))
		return false;
	net->tap_fd = open(device, O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
	return net->tap_fd != -1;
}

static void
stop_user_network(AppNetwork *net)
{
	if (net->tap_fd != -1) {
		close(net->tap_fd);
		net->tap_fd = -1;
	}
	if (net->broker > 0) {
		kill(net->broker, SIGKILL);
		while (waitpid(net->broker, NULL, 0) == -1 && errno == EINTR)
			continue;
		net->broker = 0;
	}
}

static bool
network_start(AppNetwork *net, const char *jailname, const char *id)
{
	if (net->lease == USER_NETWORK_LEASE)
		return host_pf_active() == 0 && !host_has_other_firewall() &&
		    prepare_user_tap(net, jailname, id);

	char output[4096], external[IFNAMSIZ] = "";
	char *route[] = { "/sbin/route", "-n", "get", "default", NULL };
	if (!capture_command(route, output, sizeof(output)))
		return false;
	char *field = strstr(output, "interface:");
	if (!field || sscanf(field, "interface: %15s", external) != 1)
		return false;
	for (const char *p = external; *p; p++)
		if (!isalnum((unsigned char)*p) && *p != '_')
			return false;
	/* The atomic clone ioctl does not autoload its interface driver. */
	char *module[] = { "/sbin/kldload", "-n", "if_epair", NULL };
	if (run_command(module[0], module, NULL) != 0) return false;
	int control = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (control == -1) return false;
	if (!record_session(jailname, id, net->lease, NETWORK_CREATING, false)) {
		close(control);
		return false;
	}
	struct ifreq request = { 0 };
	strlcpy(request.ifr_name, "epair", sizeof(request.ifr_name));
	bool created = ioctl(control, SIOCIFCREATE2, &request) == 0;
	close(control);
	if (!created) return false;
	request.ifr_name[sizeof(request.ifr_name) - 1] = '\0';
	strlcpy(net->host, request.ifr_name, sizeof(net->host));
	if (strncmp(net->host, "epair", 5) || strlen(net->host) < 7 || net->host[strlen(net->host) - 1] != 'a')
		return false;
	strlcpy(output, net->host, sizeof(output));
	strlcpy(net->guest, output, sizeof(net->guest));
	net->guest[strlen(net->guest) - 1] = 'b';
	/* Recovery finds this run's interface by its description; names are reused. */
	char marker[160];
	snprintf(marker, sizeof(marker), "fba:%s", jailname);
	char *describe[] = { "/sbin/ifconfig", net->host, "description", marker, NULL };
	if (run_command(describe[0], describe, NULL) != 0 ||
	    !record_session(jailname, id, net->lease, NETWORK_TAGGED, false))
		return false;

	char *interfaces[] = { "/sbin/pfctl", "-i", net->host, "-s", "Interfaces", "-v", NULL };
	if (!capture_command(interfaces, output, sizeof(output)) ||
		strncmp(output, net->host, strlen(net->host)) || strstr(output, "skip")) {
		fprintf(stderr, "PF filtering must not be skipped on the FBA interface\n");
		return false;
	}

	char rules_path[] = "/tmp/fba-network-XXXXXX";
	int fd = mkstemp(rules_path);
	if (fd == -1)
		return false;
	FILE *rules = fdopen(fd, "w");
	if (rules == NULL) {
		close(fd);
		unlink(rules_path);
		return false;
	}
	/* Match tags classify permissions; only the host's rules may pass/create states. */
	fprintf(rules,
	    "table <fba_private> const { 0.0.0.0/8, 10.0.0.0/8, 100.64.0.0/10, 127.0.0.0/8, 169.254.0.0/16, 172.16.0.0/12, 192.0.0.0/24, 192.0.2.0/24, 192.168.0.0/16, 198.18.0.0/15, 198.51.100.0/24, 203.0.113.0/24, 224.0.0.0/3 }\n"
	    "nat on %s inet from %s to any -> (%s)\n"
	    "match in on %s inet proto { tcp udp } from %s to ! <fba_private> tag %s\n"
	    "match in on %s to self tag %s_deny\n"
	    "match in on %s inet proto { tcp udp } from %s to %s port 53 tag %s\n"
	    "block drop in quick on %s all ! tagged %s\n"
	    "block drop out quick on %s all\n",
	    external, net->guest_address, external, net->host, net->guest_address, net->label,
	    net->host, net->label, net->host, net->guest_address, net->dns, net->label,
	    net->host, net->label, net->host);
	bool written = !ferror(rules);
	if (fclose(rules) != 0)
		written = false;
	char *load[] = { "/sbin/pfctl", "-a", net->anchor, "-f", rules_path, NULL };
	net->rules = true;
	int lock = lock_pf();
	bool loaded = written && lock != -1 && run_command(load[0], load, NULL) == 0;
	if (lock != -1)
		close(lock);
	unlink(rules_path);
	if (!loaded)
		return false;
	char gateway[INET_ADDRSTRLEN + 3];
	snprintf(gateway, sizeof(gateway), "%s/30", net->gateway);
	char *configure[] = { "/sbin/ifconfig", net->host, "inet", gateway, "up", NULL };
	if (run_command(configure[0], configure, NULL) != 0)
		return false;
	return true;
}

static bool
interface_address(int fd, const char *name, const char *address, const char *mask)
{
	struct in_aliasreq request = { 0 };
	strlcpy(request.ifra_name, name, sizeof(request.ifra_name));
	request.ifra_addr.sin_len = request.ifra_mask.sin_len = sizeof(struct sockaddr_in);
	request.ifra_addr.sin_family = request.ifra_mask.sin_family = AF_INET;
	inet_pton(AF_INET, address, &request.ifra_addr.sin_addr);
	inet_pton(AF_INET, mask, &request.ifra_mask.sin_addr);
	if (ioctl(fd, SIOCAIFADDR, &request) == -1)
		return false;
	struct ifreq flags = { 0 };
	strlcpy(flags.ifr_name, name, sizeof(flags.ifr_name));
	if (ioctl(fd, SIOCGIFFLAGS, &flags) == -1)
		return false;
	flags.ifr_flags |= IFF_UP;
	return ioctl(fd, SIOCSIFFLAGS, &flags) == 0;
}

static bool
network_in_jail(int jid, const AppNetwork *net)
{
	pid_t pid = fork();
	if (pid == 0) {
		closefrom(3);
		if (jail_attach(jid) == -1)
			_exit(1);
		int fd = socket(AF_INET, SOCK_DGRAM, 0);
		if (fd == -1 || !interface_address(fd, net->guest, net->guest_address, "255.255.255.252") ||
		    !interface_address(fd, "lo0", "127.0.0.1", "255.0.0.0"))
			_exit(2);
		close(fd);
		fd = socket(PF_ROUTE, SOCK_RAW, AF_INET);
		if (fd == -1)
			_exit(3);
		struct {
			struct rt_msghdr header;
			struct sockaddr_in destination, gateway, mask;
		} request = { 0 };
		request.header.rtm_msglen = sizeof(request);
		request.header.rtm_version = RTM_VERSION;
		request.header.rtm_type = RTM_ADD;
		request.header.rtm_flags = RTF_UP | RTF_GATEWAY | RTF_STATIC;
		request.header.rtm_addrs = RTA_DST | RTA_GATEWAY | RTA_NETMASK;
		request.header.rtm_seq = 1;
		request.header.rtm_pid = getpid();
		request.destination.sin_len = request.gateway.sin_len = request.mask.sin_len = sizeof(struct sockaddr_in);
		request.destination.sin_family = request.gateway.sin_family = request.mask.sin_family = AF_INET;
		inet_pton(AF_INET, net->gateway, &request.gateway.sin_addr);
		if (write(fd, &request, sizeof(request)) != sizeof(request))
			_exit(4);
		struct pollfd pollfd = { .fd = fd, .events = POLLIN };
		char reply[2048];
		if (poll(&pollfd, 1, 3000) != 1 || read(fd, reply, sizeof(reply)) < (ssize_t)sizeof(struct rt_msghdr))
			_exit(5);
		struct rt_msghdr ack;
		memcpy(&ack, reply, sizeof(ack));
		_exit(ack.rtm_errno == 0 && ack.rtm_seq == 1 && ack.rtm_pid == getpid() ? 0 : 6);
	}
	return pid > 0 && wait_child(pid) == 0;
}

/* Caller holds the PF lock. Every step runs even if an earlier one fails. */
static bool
flush_network(const AppNetwork *net)
{
	char *guest = (char *)net->guest_address, *anchor = (char *)net->anchor;
	/* The address is exclusively leased to this run; preflight refuses pre-existing states. */
	char *commands[][6] = {
		{ "/sbin/pfctl", "-k", guest, NULL },
		{ "/sbin/pfctl", "-k", "0.0.0.0/0", "-k", guest, NULL },
		{ "/sbin/pfctl", "-k", "nat", "-k", guest, NULL },
		{ "/sbin/pfctl", "-a", anchor, "-F", "rules", NULL },
		{ "/sbin/pfctl", "-a", anchor, "-F", "nat", NULL },
		{ "/sbin/pfctl", "-a", anchor, "-F", "Tables", NULL },
	};
	bool ok = true;
	for (size_t i = net->lease_lock > 0 ? 0 : 3; i < sizeof(commands) / sizeof(commands[0]); i++)
		if (run_command(commands[i][0], commands[i], NULL) != 0)
			ok = false;
	return ok;
}

static bool
destroy_interface(const char *name)
{
	char *destroy[] = { "/sbin/ifconfig", (char *)name, "destroy", NULL };
	return run_command(destroy[0], destroy, NULL) == 0;
}

static bool interface_belongs_to(const char *, const char *);

static bool
destroy_user_tap(const AppNetwork *net, const char *jailname)
{
	/* The VNET may already have destroyed the TAP when its jail stopped. */
	struct if_nameindex *interfaces = if_nameindex();
	if (interfaces == NULL)
		return false;
	bool ok = true;
	for (struct if_nameindex *i = interfaces; i->if_name; i++) {
		if (!strcmp(net->host, i->if_name)) {
			ok = interface_belongs_to(i->if_name, jailname) && destroy_interface(i->if_name);
			break;
		}
	}
	if_freenameindex(interfaces);
	return ok;
}

static bool
network_stop(AppNetwork *net, const char *jailname)
{
	bool ok = !net->host[0] || (net->lease == USER_NETWORK_LEASE && net->moved ?
	    destroy_user_tap(net, jailname) : destroy_interface(net->host));
	if (net->rules) {
		int lock = lock_pf();
		if (lock == -1 || !flush_network(net))
			ok = false;
		if (lock != -1)
			close(lock);
	}
	if (net->lease_lock > 0)
		close(net->lease_lock);
	*net = (AppNetwork){ 0 };
	return ok;
}

static bool
render_name(const char *name)
{
	if (strncmp(name, "renderD", 7) != 0 || !name[7] || strlen(name) > 16)
		return false;
	for (const char *p = name + 7; *p; p++)
		if (!isdigit((unsigned char)*p))
			return false;
	return true;
}

/*
 * drm-kmod publishes dri/renderD<N> as an alias (a symlink) of drm/<N>.
 * Return the real node, 0 for an unexpected link, or -1 on error.
 */
static int
resolve_render_node(const char *dev, const char *name, char source[64], char relative[32])
{
	char target[32], expected[32];
	struct stat st;
	const char *number = name + strlen("renderD");
	if (snprintf(relative, 32, "dri/%s", name) >= 32 ||
	    snprintf(source, 64, "%s/%s", dev, relative) >= 64 || lstat(source, &st) == -1)
		return -1;
	if (!S_ISLNK(st.st_mode))
		return 1;
	ssize_t n = readlink(source, target, sizeof(target) - 1);
	if (n == -1)
		return -1;
	target[n] = '\0';
	snprintf(expected, sizeof(expected), "../drm/%s", number);
	if (strcmp(target, expected) != 0)
		return 0;
	snprintf(relative, 32, "drm/%s", number);
	return snprintf(source, 64, "%s/%s", dev, relative) < 64 ? 1 : -1;
}

static bool
unhide_device(const char *ruleset, const char *path)
{
	char *argv[] = { "/sbin/devfs", "rule", "-s", (char *)ruleset, "add", "path", (char *)path, "unhide", NULL };
	return run_command(argv[0], argv, NULL) == 0;
}

static bool
audio_name(const char *name)
{
	if (strncmp(name, "dsp", 3) || !name[3] || strlen(name) > 16) return false;
	for (const char *p = name + 3; *p; p++)
		if (!isdigit((unsigned char)*p)) return false;
	return true;
}

static bool
camera_name(const char *name)
{
	if (strncmp(name, "video", 5) || !name[5] || strlen(name) > 16) return false;
	for (const char *p = name + 5; *p; p++)
		if (!isdigit((unsigned char)*p)) return false;
	return true;
}

static int
caller_device(const char *source, const struct stat *st, const char *username, uid_t uid, gid_t gid, int access_mode)
{
	if (!S_ISCHR(st->st_mode) || st->st_uid != 0) return 0;
	pid_t pid = fork();
	if (pid == -1) return -1;
	if (pid == 0) {
		closefrom(3);
		if (initgroups(username, gid) == -1 || setgid(gid) == -1 || setuid(uid) == -1)
			_exit(1);
		_exit(access(source, access_mode) == 0 ? 0 : 1);
	}
	return wait_child(pid) == 0 ? 1 : 0;
}

static bool
expose_device(const char *ruleset, const char *relative, const struct stat *st, mode_t mask)
{
	char group[32], mode[16];
	snprintf(group, sizeof(group), "%u", (unsigned)st->st_gid);
	snprintf(mode, sizeof(mode), "%04o", (unsigned)(st->st_mode & mask & 0666));
	/* Root ownership prevents an app from widening a direction-limited media grant. */
	char *argv[] = { "/sbin/devfs", "rule", "-s", (char *)ruleset, "add", "path", (char *)relative,
		"unhide", "user", "0", "group", group, "mode", mode, NULL };
	return run_command(argv[0], argv, NULL) == 0;
}

static int
prepare_devices(const char *directory, const Manifest *m, const char *username, uid_t uid, gid_t gid,
	char ruleset[16], char audio_device[64], char camera_device[64])
{
	char output[65536];
	/* Choosing a free ruleset and claiming it with its first rule must not interleave. */
	int lock = open_lock("devfs", LOCK_EX);
	if (lock == -1) return -1;
	char *sets[] = { "/sbin/devfs", "rule", "showsets", NULL };
	if (!capture_command(sets, output, sizeof(output))) return -1;
	bool occupied[1024] = { false };
	char *end, *cursor = output;
	while (*cursor) {
		unsigned long id = strtoul(cursor, &end, 10);
		if (end == cursor) return -1;
		if (id >= 60000 && id < 61024) occupied[id - 60000] = true;
		cursor = end;
		while (isspace((unsigned char)*cursor)) cursor++;
	}
	unsigned id;
	for (id = 0; id < 1024 && occupied[id]; id++) {}
	if (id == 1024) return -1;
	snprintf(ruleset, 16, "%u", 60000 + id);
	char *hide[] = { "/sbin/devfs", "rule", "-s", ruleset, "add", "hide", NULL };
	if (run_command(hide[0], hide, NULL) != 0) return -1;
	close(lock);
	static const char *const basic[] = { "null", "zero", "random", "urandom" };
	for (size_t i = 0; i < sizeof(basic) / sizeof(basic[0]); i++)
		if (!unhide_device(ruleset, basic[i])) return -1;
	int gpu_count = 0, exposed = 0;
	const char *directories[] = { "/dev/dri", "/dev" };
	for (size_t i = 0; i < 2; i++) {
		if (i == 0 && !m->gpu) continue;
		if (i == 1 && !m->audio_playback && !m->audio_record && !m->camera) continue;
		DIR *dir = opendir(directories[i]);
		if (dir == NULL) {
			if (errno == ENOENT) continue;
			return -1;
		}
		bool ok = true;
		struct dirent *entry;
		while ((entry = readdir(dir))) {
			const char *name = entry->d_name;
			bool gpu = i == 0 && render_name(name);
			bool audio = i == 1 && audio_name(name) && (m->audio_playback || m->audio_record);
			bool camera = i == 1 && camera_name(name) && m->camera;
			if (!gpu && !audio && !camera) continue;
			int access_mode = R_OK | W_OK;
			mode_t mask = 0666;
			if (audio) {
				access_mode = (m->audio_playback ? W_OK : 0) | (m->audio_record ? R_OK : 0);
				mask = (m->audio_playback ? 0222 : 0) | (m->audio_record ? 0444 : 0);
			}
			char source[64], relative[32];
			struct stat st;
			if (gpu) {
				int resolved = resolve_render_node("/dev", name, source, relative);
				if (resolved < 0) { ok = false; break; }
				if (resolved == 0) continue;
			} else if (snprintf(source, sizeof(source), "%s/%s", directories[i], name) >= (int)sizeof(source) ||
				snprintf(relative, sizeof(relative), "%s", name) >= (int)sizeof(relative)) { ok = false; break; }
			if (lstat(source, &st) == -1) { ok = false; break; }
			int allowed = caller_device(source, &st, username, uid, gid, access_mode);
			if (allowed < 0) { ok = false; break; }
			if (!allowed) continue;
			char alias[32];
			snprintf(alias, sizeof(alias), "dri/%s", name);
			bool linked = gpu && strcmp(relative, alias) != 0;
			if (++exposed > 64 || (gpu && !unhide_device(ruleset, "dri")) ||
				(linked && (!unhide_device(ruleset, "drm") || !unhide_device(ruleset, alias))) ||
				!expose_device(ruleset, relative, &st, mask)) { ok = false; break; }
			if (gpu) gpu_count++;
			if (audio && !audio_device[0]) strlcpy(audio_device, source, 64);
			if (camera && !camera_device[0]) strlcpy(camera_device, source, 64);
		}
		closedir(dir);
		if (!ok) return -1;
	}
	char options[64];
	snprintf(options, sizeof(options), "nosuid,noexec,ruleset=%s", ruleset);
	char *mount[] = { "/sbin/mount", "-t", "devfs", "-o", options, "devfs", (char *)directory, NULL };
	if (run_command(mount[0], mount, NULL) != 0) return -1;
	return gpu_count;
}
