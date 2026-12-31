/* Stable bit positions for each installation's per-user permission preferences. */
static const struct {
	const char *key;
	size_t offset;
} app_permissions[] = {
	{ "network", offsetof(Manifest, network) },
	{ "gpu", offsetof(Manifest, gpu) },
	{ "audio-playback", offsetof(Manifest, audio_playback) },
	{ "audio-record", offsetof(Manifest, audio_record) },
	{ "camera", offsetof(Manifest, camera) },
	{ "file-open", offsetof(Manifest, file_open) },
	{ "file-save", offsetof(Manifest, file_save) },
	{ "notifications", offsetof(Manifest, notifications) },
	{ "accessibility", offsetof(Manifest, accessibility) },
	{ "image-generation", offsetof(Manifest, image_generation) },
};

#define APP_PERMISSION_COUNT (sizeof(app_permissions) / sizeof(app_permissions[0]))
_Static_assert(APP_PERMISSION_COUNT < 32, "Permission preferences use a 32-bit mask");

static bool *
manifest_permission(Manifest *m, size_t index)
{
	return (bool *)((char *)m + app_permissions[index].offset);
}

static bool
permission_path(char path[PATH_MAX], const char *appdir, uid_t uid)
{
	return snprintf(path, PATH_MAX, "%s/.permissions-%u", appdir, (unsigned)uid) < PATH_MAX;
}

static bool
read_permissions(const char *appdir, uid_t uid, uint32_t *denied)
{
	char path[PATH_MAX], data[10];
	struct stat st;
	if (!permission_path(path, appdir, uid))
		return false;
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd == -1) {
		*denied = 0;
		return errno == ENOENT;
	}
	bool valid = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
	    st.st_uid == 0 && (st.st_mode & 022) == 0 && st.st_size == 9 &&
	    read(fd, data, sizeof(data)) == 9 && data[8] == '\n';
	close(fd);
	if (!valid)
		return false;
	data[8] = '\0';
	if (strspn(data, "0123456789abcdef") != 8)
		return false;
	unsigned long value = strtoul(data, NULL, 16);
	if (value >= (1UL << APP_PERMISSION_COUNT))
		return false;
	*denied = (uint32_t)value;
	return true;
}

static bool
write_permissions(const char *appdir, uid_t uid, uint32_t denied)
{
	char path[PATH_MAX], temp[PATH_MAX], data[10];
	if (!permission_path(path, appdir, uid) ||
	    snprintf(temp, sizeof(temp), "%s/.permissions-XXXXXX", appdir) >= (int)sizeof(temp) ||
	    snprintf(data, sizeof(data), "%08x\n", (unsigned)denied) != 9)
		return false;
	int fd = mkstemp(temp);
	if (fd == -1)
		return false;
	bool ok = fchmod(fd, 0644) == 0 && write(fd, data, 9) == 9 && fsync(fd) == 0;
	if (close(fd) == -1)
		ok = false;
	if (ok && !interrupted && rename(temp, path) == 0)
		return true;
	unlink(temp);
	return false;
}

static void
restrict_permissions(Manifest *m, uint32_t denied)
{
	for (size_t i = 0; i < APP_PERMISSION_COUNT; i++)
		if (denied & (UINT32_C(1) << i))
			*manifest_permission(m, i) = false;
}

static bool
load_app_permissions(const char *id, uid_t uid, char appdir[PATH_MAX],
    Manifest *m, uint32_t *denied)
{
	char root[PATH_MAX];
	return valid_id(id) && snprintf(appdir, PATH_MAX, "%s/%s", FBA_DB, id) < PATH_MAX &&
	    installed_root(appdir, root, m) && strcmp(id, m->id) == 0 &&
	    read_permissions(appdir, uid, denied);
}

static int
print_app_permissions(const char *id)
{
	char appdir[PATH_MAX];
	Manifest m;
	uint32_t denied;
	if (!load_app_permissions(id, getuid(), appdir, &m, &denied)) {
		fprintf(stderr, "App is unavailable or its permission settings are invalid\n");
		return EX_NOINPUT;
	}
	printf("%s\n%s\n%s\n", m.name, m.version,
	    m.wayland ? "Wayland" : m.gui ? "Nested X11" : "Console");
	for (size_t i = 0; i < APP_PERMISSION_COUNT; i++) {
		bool declared = *manifest_permission(&m, i);
		printf("%s\t%s\n", app_permissions[i].key, !declared ? "unavailable" :
		    (denied & (UINT32_C(1) << i)) ? "off" : "on");
	}
	return 0;
}

static int
set_app_permission(const char *id, const char *key, const char *state, uid_t uid)
{
	char appdir[PATH_MAX];
	Manifest m;
	uint32_t denied;
	size_t i;
	for (i = 0; i < APP_PERMISSION_COUNT; i++)
		if (strcmp(key, app_permissions[i].key) == 0)
			break;
	if (uid == 0 || i == APP_PERMISSION_COUNT ||
	    (strcmp(state, "on") != 0 && strcmp(state, "off") != 0))
		return EX_USAGE;
	int lock = lock_database();
	if (lock == -1)
		return EX_TEMPFAIL;
	int result = EX_NOINPUT;
	if (!load_app_permissions(id, uid, appdir, &m, &denied) || !app_idle(appdir, id)) {
		fprintf(stderr, "Stop the app before changing its permissions and check its installation\n");
	} else if (!*manifest_permission(&m, i)) {
		fprintf(stderr, "The installed bundle does not grant this permission\n");
		result = EX_NOPERM;
	} else {
		uint32_t bit = UINT32_C(1) << i;
		denied = strcmp(state, "on") == 0 ? denied & ~bit : denied | bit;
		result = write_permissions(appdir, uid, denied) ? 0 : EX_IOERR;
		if (result != 0)
			fprintf(stderr, "Could not save the app permission setting\n");
	}
	close(lock);
	return result;
}
