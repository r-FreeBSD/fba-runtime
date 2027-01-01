#define FBA_LIMITS FBA_PREFIX "/etc/fba/require-resource-limits"
#define FBA_DISK_LIMIT (1024ULL * 1024ULL * 1024ULL)
#define FBA_ZFS "/sbin/zfs"

/* A persistent administrator opt-in makes a missing pool or RACCT fail closed. */
static int
resource_limits_enabled(void)
{
	struct stat st;
	if (lstat(FBA_LIMITS, &st) == -1)
		return errno == ENOENT ? 0 : -1;
	return S_ISREG(st.st_mode) && st.st_uid == 0 && (st.st_mode & 022) == 0 ? 1 : -1;
}

static const char *const jail_limits[] = {
	"maxproc:deny=64/jail",
	"nthr:deny=256/jail",
	"vmemoryuse:deny=2147483648/jail",
	/* Resident-page reclaim can leave a process over budget. */
	"memoryuse:sigkill=1073741824/jail",
	"swapuse:deny=1073741824/jail",
	"pcpu:deny=50/jail"
};

static bool
jail_limits_available(const char *name)
{
	char filter[160], result[2];
	snprintf(filter, sizeof(filter), "jail:%s", name);
	/* Adding a deny rule can replace an existing rule for the same resource. */
	if (rctl_get_rules(filter, strlen(filter) + 1, result, sizeof(result)) == 0)
		return result[0] == '\0';
	return false;
}

static bool
apply_jail_limits(const char *name, bool remove)
{
	bool ok = true;
	for (size_t i = 0; i < sizeof(jail_limits) / sizeof(jail_limits[0]); i++) {
		char rule[192];
		snprintf(rule, sizeof(rule), "jail:%s:%s", name, jail_limits[i]);
		if (remove) {
			if (rctl_remove_rule(rule, strlen(rule) + 1, NULL, 0) == -1 &&
			    errno != ENOENT && errno != ESRCH && errno != ENOSYS)
				ok = false;
		} else if (rctl_add_rule(rule, strlen(rule) + 1, NULL, 0) == -1) {
			fprintf(stderr, "Could not apply %s: %s\n", rule, strerror(errno));
			return false;
		}
	}
	return ok;
}

static bool
check_disk_quota(char *dataset)
{
	int output[2];
	if (pipe2(output, O_CLOEXEC) == -1)
		return false;
	pid_t child = fork();
	if (child == 0) {
		if (dup2(output[1], STDOUT_FILENO) == -1)
			_exit(EX_OSERR);
		closefrom(3);
		char *args[] = { FBA_ZFS, "get", "-Hp", "-o", "value", "quota", dataset, NULL };
		char *env[] = { "PATH=/sbin:/bin", "LC_ALL=C", NULL };
		execve(FBA_ZFS, args, env);
		_exit(EX_OSERR);
	}
	close(output[1]);
	char value[32];
	FILE *stream = fdopen(output[0], "r");
	bool read_ok = stream != NULL && fgets(value, sizeof(value), stream) != NULL;
	if (stream != NULL)
		fclose(stream);
	else
		close(output[0]);
	if (child == -1 || wait_child(child) != 0 || !read_ok ||
	    value[0] < '0' || value[0] > '9')
		return false;
	char *end;
	unsigned long long bytes = strtoull(value, &end, 10);
	return strcmp(end, "\n") == 0 && bytes > 0 && bytes <= FBA_DISK_LIMIT;
}

static int
open_quota_state(const char *source, const char *id, const struct passwd *pw)
{
	struct statfs parent, app;
	char dataset[sizeof(parent.f_mntfromname)], mountpoint[PATH_MAX + 12];
	if (statfs(FBA_DATA, &parent) == -1 || strcmp(parent.f_fstypename, "zfs") ||
	    strcmp(parent.f_mntonname, FBA_DATA) ||
	    snprintf(dataset, sizeof(dataset), "%s/%u-%s", parent.f_mntfromname,
	    (unsigned)pw->pw_uid, id) >= (int)sizeof(dataset))
		return -1;
	int fd = open(source, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (fd == -1 && errno == ENOENT) {
		snprintf(mountpoint, sizeof(mountpoint), "mountpoint=%s", source);
		char *create[] = { FBA_ZFS, "create", "-o", "quota=1G", "-o", "setuid=off",
		    "-o", "devices=off", "-o", mountpoint, dataset, NULL };
		if (run_command(create[0], create, NULL) != 0)
			return -1;
		fd = open(source, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	}
	struct stat st;
	if (fd == -1)
		return -1;
	if (fstatfs(fd, &app) == -1 || strcmp(app.f_fstypename, "zfs") ||
	    strcmp(app.f_mntfromname, dataset) || strcmp(app.f_mntonname, source) ||
	    !check_disk_quota(dataset) || fstat(fd, &st) == -1 ||
	    (st.st_uid == 0 && ((st.st_mode & 022) != 0 || fchmod(fd, 0700) == -1 ||
	    fchown(fd, pw->pw_uid, pw->pw_gid) == -1))) {
		close(fd);
		return -1;
	}
	return fd;
}
