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
