/* AppJail owns jail creation/start/stop; FBA owns policy and image/state mounts. */
#define FBA_APPJAIL_PREFIX FBA_PREFIX "/libexec/fba-appjail"
#define FBA_APPJAIL FBA_APPJAIL_PREFIX "/bin/appjail"
#define FBA_APPJAIL_TEMPLATE FBA_APPJAIL_PREFIX "/template.conf"

typedef struct {
	char name[128], directory[PATH_MAX], root[PATH_MAX];
	bool owned;
} AppBackend;

static int
appjail_command(char *const argv[])
{
	pid_t supervisor = fork();
	if (supervisor == -1) return -1;
	if (supervisor == 0) {
		pid_t parent = getppid();
		int sig = SIGTERM;
		struct sigaction action = { .sa_handler = on_signal };
		sigemptyset(&action.sa_mask);
		sigaction(SIGTERM, &action, NULL);
		interrupted = 0;
		closefrom(3);
		/* AppJail forks shell helpers; reap the whole owned tree before teardown. */
		if (parent == 1 || procctl(P_PID, 0, PROC_REAP_ACQUIRE, NULL) == -1 ||
			procctl(P_PID, 0, PROC_PDEATHSIG_CTL, &sig) == -1 || getppid() != parent)
			_exit(EX_OSERR);
		pid_t command = fork();
		if (command == 0) {
			if (dup2(STDERR_FILENO, STDOUT_FILENO) == -1) _exit(EX_OSERR);
			char *env[] = { "PATH=" FBA_PREFIX "/bin:/usr/bin:/bin:/usr/sbin:/sbin",
				"LANG=C", "APPJAIL_PREFIX=" FBA_APPJAIL_PREFIX, NULL };
			execve(FBA_APPJAIL, argv, env);
			_exit(EX_UNAVAILABLE);
		}
		int status = 0, result = EX_OSERR;
		while (command > 0 && !interrupted) {
			pid_t finished = waitpid(-1, &status, WNOHANG);
			if (finished == command) {
				result = WIFEXITED(status) ? WEXITSTATUS(status) : EX_OSERR;
				break;
			}
			if (finished == -1 && errno != EINTR) break;
			struct timespec pause = { .tv_nsec = 50000000 };
			nanosleep(&pause, NULL);
		}
		struct procctl_reaper_kill tree = { .rk_sig = SIGKILL };
		if (procctl(P_PID, 0, PROC_REAP_KILL, &tree) == -1 && errno != ESRCH)
			result = EX_OSERR;
		while (waitpid(-1, NULL, 0) > 0 || errno == EINTR) {}
		_exit(interrupted ? EX_TEMPFAIL : result);
	}
	struct timespec started;
	clock_gettime(CLOCK_MONOTONIC, &started);
	int status;
	for (;;) {
		desktop_cancelled();
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (interrupted || now.tv_sec - started.tv_sec >= 30) kill(supervisor, SIGTERM);
		pid_t finished = waitpid(supervisor, &status, WNOHANG);
		if (finished == supervisor) return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
		if (finished == -1 && errno != EINTR) return -1;
		struct timespec pause = { .tv_nsec = 50000000 };
		nanosleep(&pause, NULL);
	}
}

static bool
backend_prepare(AppBackend *backend, const char *name, const char *image)
{
	struct stat st;
	if (access(FBA_APPJAIL, X_OK) == -1 || access(FBA_APPJAIL_TEMPLATE, R_OK) == -1) {
		fprintf(stderr, "AppJail backend is unavailable; install appjail and the FBA runtime support files\n");
		return false;
	}
	if (!ensure_directory("/var/db/fba/appjail", 0700) || !ensure_directory(FBA_JAILDIR, 0700) ||
		snprintf(backend->directory, sizeof(backend->directory), "%s/%s", FBA_JAILDIR, name) >= (int)sizeof(backend->directory) ||
		snprintf(backend->root, sizeof(backend->root), "%s/jail", backend->directory) >= (int)sizeof(backend->root))
		return false;
	if (lstat(backend->directory, &st) == 0 || errno != ENOENT) {
		fprintf(stderr, "AppJail session already exists; administrator recovery required\n");
		return false;
	}
	strlcpy(backend->name, name, sizeof(backend->name));
	backend->owned = true;
	char *create[] = { FBA_APPJAIL, "jail", "create", "-I", "empty", "-t", FBA_APPJAIL_TEMPLATE, backend->name, NULL };
	if (appjail_command(create) != 0 || !ensure_directory(backend->directory, 0700) || !ensure_directory(backend->root, 0755))
		return false;
	char *mount[] = { "/sbin/mount", "-t", "nullfs", "-o", "rw,nosuid", (char *)image, backend->root, NULL };
	return run_command(mount[0], mount, NULL) == 0;
}

static int
backend_start(AppBackend *backend)
{
	char *start[] = { FBA_APPJAIL, "start", "-I", "--", backend->name, NULL };
	if (appjail_command(start) != 0) return -1;
	int jid = jail_getid(backend->name);
	char vnet[16], persist[16], enforce[16], raw[16], mount[16], chflags[16], hostname[16];
	char path[PATH_MAX];
	if (jid == -1 || jail_getv(0, "name", backend->name, "path", path, "vnet", vnet,
		"persist", persist, "enforce_statfs", enforce, "allow.raw_sockets", raw,
		"allow.mount", mount, "allow.chflags", chflags, "allow.set_hostname", hostname, NULL) == -1 ||
		strcmp(path, backend->root) || strcmp(vnet, "new") || strcmp(persist, "true") || strcmp(enforce, "2") ||
		strcmp(raw, "false") || strcmp(mount, "false") || strcmp(chflags, "false") || strcmp(hostname, "false")) {
		fprintf(stderr, "AppJail did not establish the required FBA jail policy\n");
		return -1;
	}
	return jid;
}

static bool
backend_stop(AppBackend *backend)
{
	if (!backend->owned) return true;
	int jid = jail_getid(backend->name);
	if (jid == -1) return errno == ENOENT;
	char path[PATH_MAX];
	if (jail_getv(0, "name", backend->name, "path", path, NULL) == -1 || strcmp(path, backend->root)) return false;
	char *stop[] = { FBA_APPJAIL, "stop", "-I", "--", backend->name, NULL };
	if (appjail_command(stop) != 0) return false;
	return jail_getid(backend->name) == -1 && errno == ENOENT;
}

static bool
backend_release(AppBackend *backend)
{
	if (!backend->owned) return true;
	struct statfs *mounts;
	int count = getmntinfo(&mounts, MNT_NOWAIT);
	if (count <= 0) return false;
	bool mounted = false;
	size_t length = strlen(backend->directory);
	for (int i = 0; i < count; i++) {
		const char *on = mounts[i].f_mntonname;
		if (!strcmp(on, backend->root)) {
			if (strcmp(mounts[i].f_fstypename, "nullfs")) return false;
			mounted = true;
		}
		else if (!strncmp(on, backend->directory, length) && (on[length] == '/' || !on[length])) return false;
	}
	if (mounted && unmount(backend->root, 0) == -1) {
		/* A stopped VNET jail can retain its root until TCP credentials expire. */
		if (errno != EBUSY || jail_getid(backend->name) != -1 || errno != ENOENT ||
			unmount(backend->root, MNT_FORCE) == -1) return false;
	}
	struct stat st;
	if (lstat(backend->directory, &st) == -1) return errno == ENOENT;
	return nftw(backend->directory, remove_entry, 32, FTW_DEPTH | FTW_PHYS | FTW_MOUNT) == 0;
}

/*
 * A record names what one launch may leave behind. It reaches disk before those
 * resources exist and is removed after they are gone, so remains without a
 * record were not created by this runtime and are never touched.
 */
#define FBA_SESSIONS "/var/db/fba/sessions"

static bool
sync_sessions(void)
{
	int fd = open(FBA_SESSIONS, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	bool ok = fd != -1 && fsync(fd) == 0;
	if (fd != -1)
		close(fd);
	return ok;
}

static bool
record_session(const char *jailname, const char *id, int lease)
{
	char path[PATH_MAX], temp[PATH_MAX], data[256];
	if (!ensure_directory(FBA_SESSIONS, 0700) ||
	    snprintf(path, sizeof(path), FBA_SESSIONS "/%s", jailname) >= (int)sizeof(path) ||
	    snprintf(temp, sizeof(temp), FBA_SESSIONS "/.new-XXXXXX") >= (int)sizeof(temp))
		return false;
	int length = snprintf(data, sizeof(data), "fba-session-1 %s %d\n", id, lease);
	if (length >= (int)sizeof(data))
		return false;
	int fd = mkstemp(temp);
	if (fd == -1)
		return false;
	bool ok = write(fd, data, (size_t)length) == length && fsync(fd) == 0;
	if (close(fd) == -1)
		ok = false;
	if (ok && rename(temp, path) == 0)
		return sync_sessions();
	unlink(temp);
	return false;
}

static bool
forget_session(const char *jailname)
{
	char path[PATH_MAX];
	return snprintf(path, sizeof(path), FBA_SESSIONS "/%s", jailname) < (int)sizeof(path) &&
	    (unlink(path) == 0 || errno == ENOENT) && sync_sessions();
}

/* A lease of -1 records a run without internet access. */
static bool
parse_session(const char *text, const char *id, int *lease)
{
	char recorded[128], extra;
	return sscanf(text, "fba-session-1 %127s %d %c", recorded, lease, &extra) == 2 &&
	    strcmp(recorded, id) == 0 && *lease >= -1 && *lease < FBA_LEASES;
}

/* Interface names are reused, so ownership comes from the description FBA sets. */
static bool
interface_belongs_to(const char *name, const char *jailname)
{
	char description[160] = "", expected[160];
	struct ifreq request = { 0 };
	snprintf(expected, sizeof(expected), "fba:%s", jailname);
	strlcpy(request.ifr_name, name, sizeof(request.ifr_name));
	request.ifr_buffer.buffer = description;
	request.ifr_buffer.length = sizeof(description);
	int control = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	bool found = control != -1 && ioctl(control, SIOCGIFDESCR, &request) == 0 &&
	    request.ifr_buffer.buffer != NULL && strcmp(description, expected) == 0;
	if (control != -1)
		close(control);
	return found;
}

/* Persistent jails outlive their processes. Report busy if this cannot be checked. */
static bool
jail_has_processes(int jid)
{
	int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC };
	size_t size = 0;
	if (sysctl(mib, 3, NULL, &size, NULL, 0) == -1)
		return true;
	size += size / 4;
	struct kinfo_proc *processes = malloc(size);
	if (processes == NULL || sysctl(mib, 3, processes, &size, NULL, 0) == -1) {
		free(processes);
		return true;
	}
	bool found = false;
	for (size_t i = 0; i < size / sizeof(*processes); i++)
		if (processes[i].ki_jid == jid)
			found = true;
	free(processes);
	return found;
}

static bool
recover_network(const char *jailname, int lease)
{
	if (lease == -1)
		return true;
	struct if_nameindex *interfaces = if_nameindex();
	if (interfaces == NULL)
		return false;
	bool ok = true;
	for (struct if_nameindex *i = interfaces; i->if_index != 0 || i->if_name != NULL; i++)
		if (!strncmp(i->if_name, "epair", 5) && interface_belongs_to(i->if_name, jailname) &&
		    !destroy_interface(i->if_name))
			ok = false;
	if_freenameindex(interfaces);

	AppNetwork net = { 0 };
	snprintf(net.anchor, sizeof(net.anchor), "fba/%s", jailname);
	int lock = lock_pf();
	if (lock == -1)
		return false;
	/*
	 * Launches choose addresses under this lock, so a held lease passed its checks
	 * and this run left no states for it. Steps already done, or PF not being
	 * loaded after a reboot, make pfctl fail; judge by what remains instead.
	 */
	if (!network_lease(&net, lease))
		net.lease_lock = 0;
	flush_network(&net);
	/* Cancellation kills pfctl, so nothing it reported can be trusted. */
	if (interrupted || anchor_occupied(jailname) == 1)
		ok = false;
	if (net.lease_lock > 0)
		close(net.lease_lock);
	close(lock);
	return ok;
}

/* Unmount only the device and state mounts that a launch places in its session. */
static bool
recover_mounts(const char *appdir, const char *id, const AppBackend *backend)
{
	char device[PATH_MAX], state[PATH_MAX], suffix[160];
	struct statfs *mounts;
	if (snprintf(device, sizeof(device), "%s/dev", backend->root) >= (int)sizeof(device) ||
	    snprintf(state, sizeof(state), "%s/.fba-state", backend->root) >= (int)sizeof(state) ||
	    snprintf(suffix, sizeof(suffix), "/%s", id) >= (int)sizeof(suffix))
		return false;
	int count = getmntinfo(&mounts, MNT_NOWAIT);
	if (count <= 0)
		return false;
	size_t appdir_length = strlen(appdir);
	for (int i = 0; i < count; i++) {
		const char *on = mounts[i].f_mntonname, *from = mounts[i].f_mntfromname;
		const char *type = mounts[i].f_fstypename;
		size_t length = strlen(from), tail = strlen(suffix);
		if (!strcmp(on, backend->root)) {
			if (strncmp(from, appdir, appdir_length) != 0 || from[appdir_length] != '/')
				return false;
		} else if (!strcmp(on, device)) {
			if (strcmp(type, "devfs") != 0 || unmount(on, 0) == -1)
				return false;
		} else if (!strcmp(on, state)) {
			if (strcmp(type, "nullfs") != 0 || strncmp(from, "/var/db/fba/data/", 17) != 0 ||
			    length <= tail || strcmp(from + length - tail, suffix) != 0 ||
			    unmount(on, 0) == -1)
				return false;
		}
	}
	return true;
}

static bool
recover_session(const char *appdir, const char *id, const char *jailname)
{
	char path[PATH_MAX], data[256];
	struct stat st;
	AppBackend backend = { .owned = true };
	int lease;
	if (snprintf(path, sizeof(path), FBA_SESSIONS "/%s", jailname) >= (int)sizeof(path))
		return false;
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd == -1)
		return errno == ENOENT;
	bool valid = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 &&
	    (st.st_mode & 022) == 0 && st.st_size > 0 && st.st_size < (off_t)sizeof(data) &&
	    read(fd, data, (size_t)st.st_size) == st.st_size;
	close(fd);
	if (valid) {
		data[st.st_size] = '\0';
		valid = strlen(data) == (size_t)st.st_size && parse_session(data, id, &lease);
	}
	if (!valid) {
		fprintf(stderr, "App session record is invalid; administrator recovery required: %s\n", path);
		return false;
	}
	int jid = jail_getid(jailname);
	if (jid == -1 ? errno != ENOENT : jail_has_processes(jid)) {
		fprintf(stderr, "%s is still running without its launcher; the administrator can stop its jail, %s\n", id, jailname);
		return false;
	}
	if (snprintf(backend.directory, sizeof(backend.directory), "%s/%s", FBA_JAILDIR, jailname) >= (int)sizeof(backend.directory) ||
	    snprintf(backend.root, sizeof(backend.root), "%s/jail", backend.directory) >= (int)sizeof(backend.root))
		return false;
	strlcpy(backend.name, jailname, sizeof(backend.name));
	if (!backend_stop(&backend) || !recover_network(jailname, lease) || !recover_mounts(appdir, id, &backend) ||
	    !backend_release(&backend) || !forget_session(jailname)) {
		fprintf(stderr, "Could not clean up an interrupted run of %s; administrator recovery required\n", id);
		return false;
	}
	fprintf(stderr, "Cleaned up after an interrupted run of %s\n", id);
	return true;
}
