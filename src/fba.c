#define _WITH_GETLINE
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/sockio.h>
#include <sys/sysctl.h>
#include <net/if.h>
#include <net/route.h>
#include <netinet/in.h>
#include <netinet/in_var.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <poll.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <archive.h>
#include <archive_entry.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/procctl.h>
#include <sys/resource.h>
#include <sys/rctl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <sysexits.h>
#include <unistd.h>
#include <time.h>
#include <ucl.h>
#include <pwd.h>
#include <grp.h>
#include <sys/jail.h>
#include <sys/user.h>
#include <slirp/libslirp.h>
#include <jail.h>

#ifndef FBA_PREFIX
#define FBA_PREFIX "/usr/local"
#endif
#define FBA_DB "/var/db/fba/apps"
#define FBA_DATA "/var/db/fba/data"
#define FBA_JAILDIR "/var/db/fba/appjail/jails"
#define FBA_KEYS FBA_PREFIX "/etc/fba/keys"
#define MAX_MANIFEST (64 * 1024)
#define MAX_ENTRIES 100000
#define MAX_APP_OPEN_FILES 4096
#define APP_STOP_SECONDS 5
#define MAX_ARCHIVE_BYTES (1024ULL * 1024ULL * 1024ULL)

typedef struct {
	char id[128];
	char name[256];
	char version[128];
	char summary[512];
	char runtime_release[64];
	char architecture[32];
	char command[PATH_MAX];
	char license_file[PATH_MAX];
	char package_manifest[PATH_MAX];
	bool network;
	bool gui;
	bool gpu;
	bool wayland;
	bool audio_playback;
	bool audio_record;
	bool camera;
	bool file_open;
	bool file_save;
	bool notifications;
	bool accessibility;
} Manifest;

typedef struct {
	char *path;
	mode_t mode;
	mode_t type;
} Entry;

typedef struct {
	Entry *items;
	size_t count;
	size_t capacity;
} EntryList;

static volatile sig_atomic_t interrupted;
static int desktop_lifetime = -1;

static void
on_signal(int sig)
{
	interrupted = sig;
}

static bool
desktop_cancelled(void)
{
	if (desktop_lifetime < 0) return false;
	struct pollfd lifetime = { .fd = desktop_lifetime };
	int result = poll(&lifetime, 1, 0);
	if ((result < 0 && errno != EINTR) || (lifetime.revents & (POLLERR | POLLHUP | POLLNVAL))) {
		interrupted = SIGTERM;
		return true;
	}
	return false;
}

static void
usage(void)
{
	fprintf(stderr,
	    "Usage:\n"
	    "  fba build <fba.json> [--output <bundle.fba>]\n"
	    "  fba info <bundle.fba>\n"
	    "  fba install --key <publisher> --signature <bundle.sig> <bundle.fba>\n"
	    "  fba update --key <publisher> --signature <bundle.sig> <bundle.fba>\n"
	    "  fba verify --key <publisher> --signature <bundle.sig> <bundle.fba>\n"
	    "  fba install|update --allow-unsigned <bundle.fba> (development only)\n"
	    "  fba rollback <app-id>\n"
	    "  fba list\n"
	    "  fba about <app-id> (desktop settings)\n"
	    "  fba launch <app-id> (graphical authorization)\n"
	    "  fba export-launcher <app-id> (administrator)\n"
	    "  fba app-permissions <app-id>\n"
	    "  fba run <app-id> (native doas authorization)\n"
	    "  fba run --user <account> <app-id> (administrator)\n"
	    "  fba uninstall <app-id>\n");
}

static bool
safe_text(const char *s)
{
	if (s == NULL || *s == '\0')
		return false;
	for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
		if (*p < 0x20 || *p == 0x7f)
			return false;
	}
	return true;
}

static bool
copy_string(const ucl_object_t *obj, char *out, size_t cap, const char *field)
{
	const char *s;
	size_t len;
	if (obj == NULL || ucl_object_type(obj) != UCL_STRING ||
	    (s = ucl_object_tolstring(obj, &len)) == NULL || !safe_text(s) ||
	    len != strlen(s) || strlen(s) >= cap) {
		fprintf(stderr, "Invalid or missing manifest field: %s\n", field);
		return false;
	}
	strlcpy(out, s, cap);
	return true;
}

static bool
valid_id(const char *id)
{
	static const char prefix[] = "org.r-freebsd.";
	size_t n;
	if (strncmp(id, prefix, sizeof(prefix) - 1) != 0)
		return false;
	n = strlen(id);
	if (n <= sizeof(prefix) - 1 || n >= 128 || id[n - 1] == '.')
		return false;
	for (const char *p = id + sizeof(prefix) - 1; *p; p++) {
		if (!( (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
		    (*p >= '0' && *p <= '9') || *p == '.' || *p == '-'))
			return false;
		if (*p == '.' && p[1] == '.')
			return false;
	}
	return true;
}

static bool
normalize_relative(const char *input, char *out, size_t cap)
{
	char tmp[PATH_MAX];
	size_t used = 0;
	const char *p = input;

	if (input == NULL || *input == '/' || strlen(input) >= sizeof(tmp))
		return false;
	strlcpy(tmp, input, sizeof(tmp));
	for (char *q = tmp; *q; q++) {
		if (*q == '\\' || (unsigned char)*q < 0x20 || *q == 0x7f)
			return false;
	}
	while (*p) {
		const char *start;
		size_t len;
		while (*p == '/')
			p++;
		if (*p == '\0')
			break;
		start = p;
		while (*p && *p != '/')
			p++;
		len = (size_t)(p - start);
		if (len == 1 && start[0] == '.')
			continue;
		if (len == 2 && start[0] == '.' && start[1] == '.')
			return false;
		if (used != 0) {
			if (used + 1 >= cap)
				return false;
			out[used++] = '/';
		}
		if (used + len >= cap)
			return false;
		memcpy(out + used, start, len);
		used += len;
	}
	if (used == 0) {
		strlcpy(out, ".", cap);
		return true;
	}
	out[used] = '\0';
	return true;
}

static bool
safe_symlink_target(const char *path, const char *target)
{
	char parent[PATH_MAX], work[PATH_MAX];
	char *parts[PATH_MAX / 2];
	size_t n = 0;
	char *save = NULL, *part;
	char *slash;

	if (target == NULL || *target == '\0' || strlen(target) >= sizeof(work))
		return false;
	for (const unsigned char *p = (const unsigned char *)target; *p; p++)
		if (*p == '\\' || *p < 0x20 || *p == 0x7f)
			return false;
	if (target[0] != '/') {
		strlcpy(parent, path, sizeof(parent));
		slash = strrchr(parent, '/');
		if (slash != NULL)
			*slash = '\0';
		else
			parent[0] = '\0';
		part = strtok_r(parent, "/", &save);
		while (part != NULL && n < sizeof(parts) / sizeof(parts[0])) {
			parts[n++] = part;
			part = strtok_r(NULL, "/", &save);
		}
	} else {
		n = 0;
	}
	strlcpy(work, target, sizeof(work));
	save = NULL;
	part = strtok_r(work, "/", &save);
	while (part != NULL) {
		if (strcmp(part, ".") == 0 || *part == '\0') {
			/* Skip harmless components. */
		} else if (strcmp(part, "..") == 0) {
			if (n == 0)
				return false;
			n--;
		} else if (n < sizeof(parts) / sizeof(parts[0])) {
			parts[n++] = part;
		} else {
			return false;
		}
		part = strtok_r(NULL, "/", &save);
	}
	return n != 0;
}

static const ucl_object_t *
field(const ucl_object_t *obj, const char *name)
{
	return ucl_object_lookup(obj, name);
}

static bool
parse_manifest(const char *data, size_t len, Manifest *m)
{
	struct ucl_parser *parser;
	const ucl_object_t *top = NULL, *obj, *runtime, *permissions, *array;
	int64_t version;
	ucl_object_iter_t it = NULL;
	const ucl_object_t *item;
	bool network;
	char path[PATH_MAX], format[16], device[64];

	memset(m, 0, sizeof(*m));
	parser = ucl_parser_new(UCL_PARSER_NO_FILEVARS | UCL_PARSER_NO_TIME |
	    UCL_PARSER_NO_IMPLICIT_ARRAYS | UCL_PARSER_DISABLE_MACRO);
	if (parser == NULL || !ucl_parser_add_chunk_full(parser,
	    (const unsigned char *)data, len, 0, UCL_DUPLICATE_ERROR, UCL_PARSE_UCL)) {
		fprintf(stderr, "Invalid manifest JSON: %s\n",
		    parser ? ucl_parser_get_error(parser) : "out of memory");
		if (parser != NULL)
			ucl_parser_free(parser);
		return false;
	}
	top = ucl_parser_get_object(parser);
	if (top == NULL || ucl_object_type(top) != UCL_OBJECT) {
		fprintf(stderr, "Manifest root must be a JSON object\n");
		ucl_object_unref((ucl_object_t *)top);
		ucl_parser_free(parser);
		return false;
	}
	obj = field(top, "format");
	if (!copy_string(obj, format, sizeof(format), "format") || strcmp(format, "fba") != 0) {
		fprintf(stderr, "Unsupported bundle format\n");
		goto fail;
	}
	obj = field(top, "format_version");
	if (obj == NULL || ucl_object_type(obj) != UCL_INT ||
	    !ucl_object_toint_safe(obj, &version) || version != 1) {
		fprintf(stderr, "Only FBA format_version 1 is supported\n");
		goto fail;
	}
	if (!copy_string(field(top, "id"), m->id, sizeof(m->id), "id") ||
	    !valid_id(m->id) ||
	    !copy_string(field(top, "name"), m->name, sizeof(m->name), "name") ||
	    !copy_string(field(top, "version"), m->version, sizeof(m->version), "version") ||
	    !copy_string(field(top, "summary"), m->summary, sizeof(m->summary), "summary") ||
	    !copy_string(field(top, "command"), m->command, sizeof(m->command), "command") ||
	    !copy_string(field(top, "license_file"), m->license_file,
	    sizeof(m->license_file), "license_file"))
		goto fail;
	if (m->command[0] != '/' ||
	    !normalize_relative(m->command + 1, path, sizeof(path)) ||
	    strcmp(path, ".") == 0 ||
	    !normalize_relative(m->license_file, path, sizeof(path)) ||
	    strcmp(path, ".") == 0) {
		fprintf(stderr, "Manifest paths must be safe paths inside the app image\n");
		goto fail;
	}
	runtime = field(top, "runtime");
	if (runtime == NULL || ucl_object_type(runtime) != UCL_OBJECT ||
	    !copy_string(field(runtime, "release"), m->runtime_release,
	    sizeof(m->runtime_release), "runtime.release") ||
	    !copy_string(field(runtime, "architecture"), m->architecture,
	    sizeof(m->architecture), "runtime.architecture"))
		goto fail;
	obj = field(top, "runtime_package_manifest");
	if (obj != NULL) {
		if (!copy_string(obj, m->package_manifest, sizeof(m->package_manifest),
		    "runtime_package_manifest") ||
		    !normalize_relative(m->package_manifest, path, sizeof(path)) ||
		    strcmp(path, ".") == 0) {
			fprintf(stderr, "Invalid runtime package manifest path\n");
			goto fail;
		}
	}
	permissions = field(top, "permissions");
	if (permissions == NULL || ucl_object_type(permissions) != UCL_OBJECT) {
		fprintf(stderr, "Manifest permissions object is required\n");
		goto fail;
	}
	obj = field(permissions, "network");
	if (obj == NULL || ucl_object_type(obj) != UCL_BOOLEAN) {
		fprintf(stderr, "permissions.network must be an explicit boolean\n");
		goto fail;
	}
	network = ucl_object_toboolean(obj);
	m->network = network;
	array = field(permissions, "filesystem");
	if (array == NULL || ucl_object_type(array) != UCL_ARRAY ||
	    ucl_object_iterate(array, &it, true) != NULL) {
		fprintf(stderr, "This prototype supports no host filesystem grants\n");
		goto fail;
	}
	it = NULL;
	array = field(permissions, "devices");
	if (array == NULL || ucl_object_type(array) != UCL_ARRAY) {
		fprintf(stderr, "permissions.devices must be an array\n");
		goto fail;
	}
	bool x11 = false;
	while ((item = ucl_object_iterate(array, &it, true)) != NULL) {
		if (!copy_string(item, device, sizeof(device), "permissions.devices"))
			goto fail;
		if (!strcmp(device, "nested-x11")) x11 = true;
		else if (!strcmp(device, "wayland")) m->wayland = true;
		else if (!strcmp(device, "gpu")) m->gpu = true;
		else if (!strcmp(device, "audio-playback")) m->audio_playback = true;
		else if (!strcmp(device, "audio-record")) m->audio_record = true;
		else if (!strcmp(device, "camera")) m->camera = true;
		else if (strcmp(device, "inherited-terminal")) {
			fprintf(stderr, "Unsupported device permission\n");
			goto fail;
		}
	}
	m->gui = x11 || m->wayland;
	if (x11 && m->wayland) {
		fprintf(stderr, "Choose one display transport\n");
		goto fail;
	}
	const ucl_object_t *desktop = field(permissions, "desktop");
	if (desktop) {
		if (ucl_object_type(desktop) != UCL_OBJECT) {
			fprintf(stderr, "permissions.desktop must be an object\n");
			goto fail;
		}
		it = NULL;
		while ((item = ucl_object_iterate(desktop, &it, true)) != NULL) {
			size_t key_length;
			const char *key = ucl_object_keyl(item, &key_length);
			if (!key || strlen(key) != key_length || ucl_object_type(item) != UCL_BOOLEAN) {
				fprintf(stderr, "Desktop permissions must be explicit booleans\n");
				goto fail;
			}
			bool value = ucl_object_toboolean(item);
			if (!strcmp(key, "file-open")) m->file_open = value;
			else if (!strcmp(key, "file-save")) m->file_save = value;
			else if (!strcmp(key, "notifications")) m->notifications = value;
			else if (!strcmp(key, "accessibility")) m->accessibility = value;
			else {
				fprintf(stderr, "Unsupported desktop permission\n");
				goto fail;
			}
		}
		if (!m->gui && (m->file_open || m->file_save || m->notifications || m->accessibility)) {
			fprintf(stderr, "Desktop mediation requires a graphical app\n");
			goto fail;
		}
	}
	ucl_object_unref((ucl_object_t *)top);
	ucl_parser_free(parser);
	return true;
fail:
	ucl_object_unref((ucl_object_t *)top);
	ucl_parser_free(parser);
	return false;
}

static bool
entry_add(EntryList *list, const char *path, mode_t mode, mode_t type)
{
	Entry *next;
	if (list->count >= MAX_ENTRIES)
		return false;
	if (list->count == list->capacity) {
		size_t capacity = list->capacity ? list->capacity * 2 : 128;
		next = realloc(list->items, capacity * sizeof(*next));
		if (next == NULL)
			return false;
		list->items = next;
		list->capacity = capacity;
	}
	list->items[list->count].path = strdup(path);
	if (list->items[list->count].path == NULL)
		return false;
	list->items[list->count].mode = mode;
	list->items[list->count].type = type;
	list->count++;
	return true;
}

static int
entry_cmp(const void *a, const void *b)
{
	const Entry *ea = a, *eb = b;
	return strcmp(ea->path, eb->path);
}

static void
entry_list_free(EntryList *list)
{
	for (size_t i = 0; i < list->count; i++)
		free(list->items[i].path);
	free(list->items);
	memset(list, 0, sizeof(*list));
}

static Entry *
entry_find(EntryList *list, const char *path)
{
	Entry key = { .path = (char *)path };
	return bsearch(&key, list->items, list->count, sizeof(*list->items), entry_cmp);
}

static bool
validate_archive(int fd, Manifest *manifest, EntryList *list)
{
	struct archive *a = NULL;
	struct archive_entry *entry;
	char *manifest_data = NULL;
	size_t manifest_len = 0;
	uint64_t total = 0;
	bool found_manifest = false, ok = false;
	int r = ARCHIVE_FATAL;

	a = archive_read_new();
	if (a == NULL)
		goto done;
	archive_read_support_filter_gzip(a);
	archive_read_support_filter_none(a);
	archive_read_support_format_tar(a);
	if (archive_read_open_fd(a, fd, 10240) != ARCHIVE_OK) {
		fprintf(stderr, "Cannot open FBA archive: %s\n", archive_error_string(a));
		goto done;
	}
	while (!interrupted && (r = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
		const char *raw = archive_entry_pathname(entry);
		const char *target = archive_entry_symlink(entry);
		char path[PATH_MAX];
		mode_t type = archive_entry_filetype(entry);
		la_int64_t size = archive_entry_size(entry);
		if (!normalize_relative(raw, path, sizeof(path))) {
			fprintf(stderr, "Unsafe archive path rejected\n");
			goto done;
		}
		if (strncmp(path, ".fba-", 5) == 0 || strncmp(path, "dev/", 4) == 0) {
			fprintf(stderr, "Archive uses a reserved runtime path\n");
			goto done;
		}
		if (type != AE_IFREG && type != AE_IFDIR && type != AE_IFLNK) {
			fprintf(stderr, "Special archive entry rejected: %s\n", path);
			goto done;
		}
		if (archive_entry_hardlink(entry) != NULL) {
			fprintf(stderr, "Hard links are not supported: %s\n", path);
			goto done;
		}
		if (type == AE_IFLNK && !safe_symlink_target(path, target)) {
			fprintf(stderr, "Unsafe symlink rejected: %s\n", path);
			goto done;
		}
		if (size < 0 || (uint64_t)size > MAX_ARCHIVE_BYTES ||
		    total > MAX_ARCHIVE_BYTES - (uint64_t)size) {
			fprintf(stderr, "Archive size limit exceeded\n");
			goto done;
		}
		total += (uint64_t)size;
		if (!entry_add(list, path, archive_entry_perm(entry), type)) {
			fprintf(stderr, "Too many archive entries or out of memory\n");
			goto done;
		}
		if (strcmp(path, "manifest.json") == 0) {
			if (found_manifest || type != AE_IFREG || size > MAX_MANIFEST) {
				fprintf(stderr, "Invalid or duplicate manifest.json\n");
				goto done;
			}
			manifest_data = malloc((size_t)size + 1);
			if (manifest_data == NULL)
				goto done;
			while (manifest_len < (size_t)size) {
				la_ssize_t n = archive_read_data(a,
				    manifest_data + manifest_len, (size_t)size - manifest_len);
				if (n <= 0)
					goto done;
				manifest_len += (size_t)n;
			}
			manifest_data[manifest_len] = '\0';
			found_manifest = true;
		} else if (archive_read_data_skip(a) != ARCHIVE_OK) {
			goto done;
		}
	}
	if (r != ARCHIVE_EOF || !found_manifest) {
		fprintf(stderr, "Invalid archive or missing root manifest.json\n");
		goto done;
	}
	qsort(list->items, list->count, sizeof(*list->items), entry_cmp);
	for (size_t i = 1; i < list->count; i++) {
		if (strcmp(list->items[i - 1].path, list->items[i].path) == 0) {
			fprintf(stderr, "Duplicate archive path rejected: %s\n", list->items[i].path);
			goto done;
		}
	}
	for (size_t i = 0; i < list->count; i++) {
		char parent[PATH_MAX], *slash;
		strlcpy(parent, list->items[i].path, sizeof(parent));
		while ((slash = strrchr(parent, '/')) != NULL) {
			*slash = '\0';
			Entry *ancestor = entry_find(list, parent);
			if (ancestor != NULL && ancestor->type != AE_IFDIR) {
				fprintf(stderr, "Non-directory archive ancestor: %s\n", parent);
				goto done;
			}
		}
	}
	if (!parse_manifest(manifest_data, manifest_len, manifest))
		goto done;
	char command_rel[PATH_MAX], license_rel[PATH_MAX], packages_rel[PATH_MAX];
	normalize_relative(manifest->command + 1, command_rel, sizeof(command_rel));
	normalize_relative(manifest->license_file, license_rel, sizeof(license_rel));
	Entry *command_entry = entry_find(list, command_rel);
	Entry *license_entry = entry_find(list, license_rel);
	if (command_entry == NULL || command_entry->type != AE_IFREG ||
	    (command_entry->mode & 0111) == 0 || license_entry == NULL ||
	    license_entry->type != AE_IFREG) {
		fprintf(stderr, "Manifest command or license file is missing or invalid\n");
		goto done;
	}
	if (manifest->package_manifest[0] != '\0') {
		normalize_relative(manifest->package_manifest, packages_rel, sizeof(packages_rel));
		Entry *packages_entry = entry_find(list, packages_rel);
		if (packages_entry == NULL || packages_entry->type != AE_IFREG) {
			fprintf(stderr, "Runtime package manifest is missing\n");
			goto done;
		}
	}
	ok = true;
done:
	free(manifest_data);
	if (a != NULL)
		archive_read_free(a);
	return ok;
}

static int
snapshot_bundle(const char *filename)
{
	char temp[] = "/tmp/fba-bundle.XXXXXX", buffer[65536];
	struct stat st;
	int source = -1, snapshot = -1;
	uint64_t total = 0;
	ssize_t n;

	source = open(filename, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (source == -1 || fstat(source, &st) == -1 || !S_ISREG(st.st_mode) ||
	    st.st_size <= 0 || (uint64_t)st.st_size > MAX_ARCHIVE_BYTES)
		goto fail;
	snapshot = mkstemp(temp);
	if (snapshot == -1)
		goto fail;
	unlink(temp);
	if (fcntl(snapshot, F_SETFD, FD_CLOEXEC) == -1)
		goto fail;
	while (!interrupted && (n = read(source, buffer, sizeof(buffer))) != 0) {
		if (n < 0) {
			if (errno == EINTR)
				continue;
			goto fail;
		}
		if ((uint64_t)n > MAX_ARCHIVE_BYTES - total)
			goto fail;
		total += (uint64_t)n;
		for (ssize_t offset = 0; offset < n;) {
			ssize_t written = write(snapshot, buffer + offset, (size_t)(n - offset));
			if (written < 0 && errno == EINTR)
				continue;
			if (written <= 0)
				goto fail;
			offset += written;
		}
	}
	if (interrupted)
		goto fail;
	close(source);
	if (lseek(snapshot, 0, SEEK_SET) != -1)
		return snapshot;
	source = -1;
fail:
	fprintf(stderr, "Cannot snapshot regular FBA bundle (limit 1 GiB): %s\n", filename);
	if (source != -1)
		close(source);
	if (snapshot != -1)
		close(snapshot);
	return -1;
}

static bool
parse_installed_manifest(int directory, Manifest *manifest)
{
	int fd = -1;
	struct stat st;
	char *data = NULL;
	size_t offset = 0;
	bool ok = false;
	fd = openat(directory, "manifest.json", O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd == -1 || fstat(fd, &st) == -1 || !S_ISREG(st.st_mode) ||
	    st.st_uid != 0 || (st.st_mode & 022) != 0 ||
	    st.st_size <= 0 || st.st_size > MAX_MANIFEST) {
		fprintf(stderr, "Cannot read installed manifest\n");
		goto done;
	}
	data = malloc((size_t)st.st_size + 1);
	if (data == NULL)
		goto done;
	while (offset < (size_t)st.st_size) {
		ssize_t n = read(fd, data + offset, (size_t)st.st_size - offset);
		if (n <= 0)
			goto done;
		offset += (size_t)n;
	}
	data[offset] = '\0';
	ok = parse_manifest(data, offset, manifest);
done:
	if (fd != -1)
		close(fd);
	free(data);
	return ok;
}

/* Accept only "MAJOR.MINOR-RELEASE[-pN]" or "MAJOR.MINOR-STABLE[-...]". */
static bool
parse_release(const char *text, unsigned long *major, unsigned long *minor, bool *stable)
{
	char *end;
	if (!isdigit((unsigned char)*text))
		return false;
	*major = strtoul(text, &end, 10);
	if (*end != '.' || !isdigit((unsigned char)end[1]))
		return false;
	*minor = strtoul(end + 1, &end, 10);
	if (*major > 1000 || *minor > 1000)
		return false;
	*stable = strncmp(end, "-STABLE", 7) == 0;
	if (!*stable && strncmp(end, "-RELEASE", 8) != 0)
		return false;
	end += *stable ? 7 : 8;
	return *end == '\0' || *end == '-';
}

/*
 * Bundles carry their own userland, so only the kernel ABI matters. FreeBSD keeps
 * it backward compatible within a major version. Development branches make no
 * such promise and still need an exact match.
 */
static bool
release_compatible(const char *bundle, const char *host)
{
	unsigned long bundle_major, bundle_minor, host_major, host_minor;
	bool bundle_stable, host_stable;
	if (strcmp(bundle, host) == 0)
		return true;
	return parse_release(bundle, &bundle_major, &bundle_minor, &bundle_stable) &&
	    parse_release(host, &host_major, &host_minor, &host_stable) &&
	    bundle_major == host_major && (host_minor > bundle_minor ||
	    (host_minor == bundle_minor && (host_stable || !bundle_stable)));
}

static bool
runtime_matches(const Manifest *m)
{
	struct utsname u;
	if (uname(&u) == -1)
		return false;
	if (strcmp(m->architecture, u.machine) != 0 ||
	    !release_compatible(m->runtime_release, u.release)) {
		fprintf(stderr, "Bundle needs FreeBSD %s/%s or a later release of the same major version; host is %s/%s\n",
		    m->runtime_release, m->architecture, u.release, u.machine);
		return false;
	}
	return true;
}

static void
print_info(const Manifest *m, const char *bundle)
{
	struct stat st;
	printf("Name: %s\nID: %s\nVersion: %s\nSummary: %s\n",
	    m->name, m->id, m->version, m->summary);
	printf("Runtime: FreeBSD %s / %s\nCommand: %s\nLicense file: %s\n",
	    m->runtime_release, m->architecture, m->command, m->license_file);
	printf("Network permission: %s\nHost filesystem grants: none\n",
	    m->network ? "yes" : "no");
	printf("GPU permission: %s\n", m->gpu ? "render nodes (optional)" : "none");
	printf("Display permission: %s\n", m->wayland ? "isolated Wayland" : m->gui ? "dedicated nested X11 (legacy)" : "none");
	printf("Desktop: file-open=%s file-save=%s notifications=%s accessibility=%s\n",
		m->file_open ? "ask" : "off", m->file_save ? "ask" : "off", m->notifications ? "filtered" : "off", m->accessibility ? "filtered" : "off");
	printf("Media: audio-playback=%s audio-record=%s camera=%s\n",
		m->audio_playback ? "permitted" : "off", m->audio_record ? "permitted" : "off", m->camera ? "permitted" : "off");
	if (bundle != NULL && stat(bundle, &st) == 0)
		printf("Bundle image: %s (%lld bytes)\n", bundle, (long long)st.st_size);
	if (m->package_manifest[0] != '\0')
		printf("Runtime package list: %s\n", m->package_manifest);
}

static bool
create_directory(const char *path, mode_t mode)
{
	/* Authorization tools may mask out traversal of new runtime directories. */
	mode_t previous = umask(0);
	int result = mkdir(path, mode);
	int saved_errno = errno;
	umask(previous);
	errno = saved_errno;
	return result == 0;
}

static bool
ensure_directory(const char *path, mode_t mode)
{
	struct stat st;
	if (lstat(path, &st) == 0) {
		if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) || st.st_uid != 0 ||
		    (st.st_mode & 022) != 0) {
			fprintf(stderr, "Unsafe runtime directory: %s\n", path);
			return false;
		}
		return true;
	}
	if (errno != ENOENT || (!create_directory(path, mode) && errno != EEXIST)) {
		perror(path);
		return false;
	}
	/* Another launch may have created it first; check whatever is there now. */
	return lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == 0 &&
	    (st.st_mode & 022) == 0;
}

static bool
extract_archive(int fd, const char *root)
{
	struct archive *a = NULL, *disk = NULL;
	struct archive_entry *entry;
	int cwd = -1, r = ARCHIVE_FATAL;
	bool ok = false;
	char path[PATH_MAX], buffer[65536];
	const int options = ARCHIVE_EXTRACT_OWNER | ARCHIVE_EXTRACT_PERM |
	    ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_SECURE_SYMLINKS |
	    ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_SECURE_NOABSOLUTEPATHS |
	    ARCHIVE_EXTRACT_SAFE_WRITES;

	/* Implicit archive parents need the same traversal as explicit directories. */
	mode_t previous = umask(022);
	cwd = open(".", O_RDONLY | O_DIRECTORY);
	if (cwd == -1 || lseek(fd, 0, SEEK_SET) == -1 || chdir(root) == -1)
		goto done;
	a = archive_read_new();
	disk = archive_write_disk_new();
	if (a == NULL || disk == NULL)
		goto done;
	archive_read_support_filter_gzip(a);
	archive_read_support_filter_none(a);
	archive_read_support_format_tar(a);
	archive_write_disk_set_options(disk, options);
	archive_write_disk_set_standard_lookup(disk);
	if (archive_read_open_fd(a, fd, 10240) != ARCHIVE_OK)
		goto done;
	while (!interrupted && (r = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
		const char *raw = archive_entry_pathname(entry);
		mode_t type = archive_entry_filetype(entry);
		if (!normalize_relative(raw, path, sizeof(path)))
			goto done;
		if (strcmp(path, ".") == 0) {
			if (type != AE_IFDIR)
				goto done;
			archive_read_data_skip(a);
			continue;
		}
		if (type != AE_IFREG && type != AE_IFDIR && type != AE_IFLNK)
			goto done;
		archive_entry_set_pathname(entry, path);
		archive_entry_set_uid(entry, 0);
		archive_entry_set_gid(entry, 0);
		archive_entry_set_uname(entry, NULL);
		archive_entry_set_gname(entry, NULL);
		archive_entry_set_perm(entry, archive_entry_perm(entry) & 0755);
		r = archive_write_header(disk, entry);
		if (r < ARCHIVE_WARN)
			goto done;
		if (type == AE_IFREG) {
			la_ssize_t n;
			while (!interrupted && (n = archive_read_data(a, buffer, sizeof(buffer))) > 0) {
				if (archive_write_data(disk, buffer, (size_t)n) != n)
					goto done;
			}
			if (interrupted || n < 0)
				goto done;
		} else if (archive_read_data_skip(a) != ARCHIVE_OK) {
			goto done;
		}
		if (archive_write_finish_entry(disk) < ARCHIVE_WARN)
			goto done;
	}
	if (r == ARCHIVE_EOF && !interrupted) {
		if (archive_write_close(disk) != ARCHIVE_OK) {
			fprintf(stderr, "Finalize extracted image: %s\n", archive_error_string(disk));
			goto done;
		}
		ok = !interrupted;
	}
done:
	if (!ok && a != NULL)
		fprintf(stderr, "Safe extraction failed: %s\n", archive_error_string(a));
	if (a != NULL)
		archive_read_free(a);
	if (disk != NULL)
		archive_write_free(disk);
	if (cwd != -1) {
		fchdir(cwd);
		close(cwd);
	}
	umask(previous);
	return ok;
}

static int
open_owned_directory(int parent, const char *name)
{
	struct stat st;
	int fd = openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (fd >= 0 && (fstat(fd, &st) == -1 || st.st_uid != 0 || (st.st_mode & 022) != 0)) {
		close(fd);
		errno = EPERM;
		return -1;
	}
	return fd;
}

static int
open_regular_beneath(int root, const char *relative, bool executable)
{
	char copy[PATH_MAX], *save = NULL, *part;
	int dirfd, fd = -1;
	struct stat st;
	if (!normalize_relative(relative, copy, sizeof(copy)) || strcmp(copy, ".") == 0)
		return -1;
	dirfd = fcntl(root, F_DUPFD_CLOEXEC, 3);
	if (dirfd == -1)
		return -1;
	part = strtok_r(copy, "/", &save);
	while (part != NULL) {
		char *next = strtok_r(NULL, "/", &save);
		if (next == NULL) {
			fd = openat(dirfd, part, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
			break;
		}
		int nextfd = open_owned_directory(dirfd, part);
		close(dirfd);
		if (nextfd == -1)
			return -1;
		dirfd = nextfd;
		part = next;
	}
	close(dirfd);
	if (fd == -1 || fstat(fd, &st) == -1 || !S_ISREG(st.st_mode) || st.st_uid != 0 || (st.st_mode & 022) != 0 ||
	    (executable && (st.st_mode & 0111) == 0)) {
		if (fd != -1)
			close(fd);
		return -1;
	}
	return fd;
}

static bool
validate_extracted(int root, const Manifest *m)
{
	char rel[PATH_MAX];
	int fd;
	fd = open_regular_beneath(root, m->command + 1, true);
	if (fd == -1) {
		fprintf(stderr, "Installed command is not a regular executable file\n");
		return false;
	}
	close(fd);
	if (!normalize_relative(m->license_file, rel, sizeof(rel)) ||
	    (fd = open_regular_beneath(root, rel, false)) == -1) {
		fprintf(stderr, "Installed license file is missing or unsafe\n");
		return false;
	}
	close(fd);
	if (m->package_manifest[0] != '\0') {
		if (!normalize_relative(m->package_manifest, rel, sizeof(rel)) ||
		    (fd = open_regular_beneath(root, rel, false)) == -1) {
			fprintf(stderr, "Installed runtime package list is missing or unsafe\n");
			return false;
		}
		close(fd);
	}
	return true;
}

static bool
validate_staging(const char *path, const Manifest *m)
{
	int fd = open_owned_directory(AT_FDCWD, path);
	if (fd == -1)
		return false;
	bool ok = validate_extracted(fd, m);
	close(fd);
	return ok;
}

static bool
valid_publisher(const char *name)
{
	if (name == NULL || *name == '\0' || strlen(name) > 64)
		return false;
	for (const unsigned char *p = (const unsigned char *)name; *p; p++)
		if (!isalnum(*p) && *p != '-' && *p != '_')
			return false;
	return true;
}

static bool
verify_bundle(int bundlefd, const char *publisher, const char *signature)
{
	char keyname[80];
	unsigned char sig[64];
	int keyfd = -1, sigfd = -1;
	FILE *keyfile = NULL;
	EVP_PKEY *key = NULL;
	EVP_MD_CTX *ctx = NULL;
	struct stat st;
	void *data = MAP_FAILED;
	size_t length = 0;
	bool ok = false;
	if (!valid_publisher(publisher))
		goto done;
	snprintf(keyname, sizeof(keyname), "%s.pem", publisher);
	char keypath[PATH_MAX];
	snprintf(keypath, sizeof(keypath), "%s/%s", &FBA_KEYS[1], keyname);
	int root = open_owned_directory(AT_FDCWD, "/");
	if (root == -1)
		goto done;
	keyfd = open_regular_beneath(root, keypath, false);
	close(root);
	if (keyfd == -1 || fstat(keyfd, &st) == -1 || st.st_size > 16384)
		goto done;
	keyfile = fdopen(keyfd, "r");
	if (keyfile == NULL)
		goto done;
	keyfd = -1;
	key = PEM_read_PUBKEY(keyfile, NULL, NULL, NULL);
	if (key == NULL || EVP_PKEY_id(key) != EVP_PKEY_ED25519)
		goto done;
	sigfd = open(signature, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (sigfd == -1 || fstat(sigfd, &st) == -1 || !S_ISREG(st.st_mode) ||
	    st.st_size != (off_t)sizeof(sig) || read(sigfd, sig, sizeof(sig)) != (ssize_t)sizeof(sig) ||
	    fstat(bundlefd, &st) == -1 || st.st_size <= 0)
		goto done;
	length = (size_t)st.st_size;
	data = mmap(NULL, length, PROT_READ, MAP_PRIVATE, bundlefd, 0);
	ctx = EVP_MD_CTX_new();
	if (data == MAP_FAILED || ctx == NULL ||
	    EVP_DigestVerifyInit(ctx, NULL, NULL, NULL, key) != 1)
		goto done;
	ok = EVP_DigestVerify(ctx, sig, sizeof(sig), data, length) == 1;
done:
	if (data != MAP_FAILED)
		munmap(data, length);
	EVP_MD_CTX_free(ctx);
	EVP_PKEY_free(key);
	if (keyfile != NULL)
		fclose(keyfile);
	if (keyfd != -1)
		close(keyfd);
	if (sigfd != -1)
		close(sigfd);
	if (!ok)
		fprintf(stderr, "Bundle signature or trusted Ed25519 publisher key is invalid\n");
	return ok;
}

static bool
write_publisher(const char *appdir, const char *publisher)
{
	char path[PATH_MAX];
	int fd;
	bool ok;
	if (publisher == NULL)
		return true;
	if (snprintf(path, sizeof(path), "%s/publisher", appdir) >= (int)sizeof(path))
		return false;
	fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
	if (fd == -1)
		return false;
	ok = write(fd, publisher, strlen(publisher)) == (ssize_t)strlen(publisher) && fsync(fd) == 0;
	close(fd);
	return ok;
}

static bool
publisher_matches(const char *appdir, const char *publisher)
{
	char value[65] = {0};
	struct stat st;
	int directory = open_owned_directory(AT_FDCWD, appdir);
	if (directory == -1)
		return false;
	int fd = openat(directory, "publisher", O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	int saved = errno;
	close(directory);
	if (fd == -1)
		return saved == ENOENT && publisher == NULL;
	bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 &&
	    (st.st_mode & 022) == 0 && st.st_size > 0 && st.st_size < (off_t)sizeof(value) &&
	    read(fd, value, (size_t)st.st_size) == st.st_size && publisher != NULL &&
	    valid_publisher(value) && strcmp(value, publisher) == 0;
	close(fd);
	return ok;
}

static bool
valid_deployment(const char *name)
{
	if (strcmp(name, "root") == 0)
		return true;
	if (strlen(name) != 15 || strncmp(name, "revision-", 9) != 0)
		return false;
	for (const unsigned char *p = (const unsigned char *)name + 9; *p; p++)
		if (!isalnum(*p))
			return false;
	return true;
}

static bool
read_selection_at(int appdir, char current[32], char previous[32])
{
	char buffer[128], extra;
	struct stat st;
	int fd;
	ssize_t n;
	fd = openat(appdir, "selection", O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
	if (fd == -1 && errno == ENOENT) {
		strlcpy(current, "root", 32);
		previous[0] = '\0';
		return true;
	}
	if (fd == -1)
		return false;
	if (fstat(fd, &st) == -1 || !S_ISREG(st.st_mode) || st.st_uid != 0 ||
	    (st.st_mode & 022) != 0 || st.st_size <= 0 || st.st_size >= (off_t)sizeof(buffer)) {
		close(fd);
		return false;
	}
	n = read(fd, buffer, sizeof(buffer) - 1);
	close(fd);
	if (n != st.st_size)
		return false;
	buffer[n] = '\0';
	if (strlen(buffer) != (size_t)n ||
	    sscanf(buffer, "%31s %31s %c", current, previous, &extra) != 2 ||
	    !valid_deployment(current) || !valid_deployment(previous) ||
	    strcmp(current, previous) == 0)
		return false;
	return true;
}

static bool
read_selection(const char *appdir, char current[32], char previous[32])
{
	int fd = open_owned_directory(AT_FDCWD, appdir);
	if (fd == -1)
		return false;
	bool ok = read_selection_at(fd, current, previous);
	close(fd);
	return ok;
}

static bool
write_selection(const char *appdir, const char *current, const char *previous)
{
	char temp[PATH_MAX], path[PATH_MAX], buffer[80];
	int fd, length;
	bool ok;
	if (!valid_deployment(current) || !valid_deployment(previous) ||
	    snprintf(temp, sizeof(temp), "%s/.selection-XXXXXX", appdir) >= (int)sizeof(temp) ||
	    snprintf(path, sizeof(path), "%s/selection", appdir) >= (int)sizeof(path))
		return false;
	fd = mkstemp(temp);
	if (fd == -1)
		return false;
	length = snprintf(buffer, sizeof(buffer), "%s\n%s\n", current, previous);
	ok = fchmod(fd, 0644) == 0 && write(fd, buffer, (size_t)length) == length &&
	    fsync(fd) == 0 && rename(temp, path) == 0;
	close(fd);
	if (!ok)
		unlink(temp);
	return ok;
}

static bool
read_deployment(int appdir, const char *revision, Manifest *m)
{
	if (!valid_deployment(revision))
		return false;
	int root = open_owned_directory(appdir, revision);
	if (root == -1)
		return false;
	bool ok = parse_installed_manifest(root, m) && validate_extracted(root, m);
	close(root);
	return ok;
}

static bool
installed_root(const char *appdir, char root[PATH_MAX], Manifest *m)
{
	char current[32], previous[32];
	int fd = open_owned_directory(AT_FDCWD, appdir);
	if (fd == -1)
		return false;
	bool ok = read_selection_at(fd, current, previous) &&
	    read_deployment(fd, current, m) &&
	    snprintf(root, PATH_MAX, "%s/%s", appdir, current) < PATH_MAX;
	close(fd);
	return ok;
}

/* IDs cannot contain '_', so replacing only '.' keeps every jail name distinct. */
static bool
app_jail_name(char *out, size_t size, const char *id)
{
	if (!valid_id(id) ||
	    snprintf(out, size, "fba_%s", id + strlen("org.r-freebsd.")) >= (int)size)
		return false;
	for (char *p = out; *p; p++)
		if (*p == '.')
			*p = '_';
	return true;
}

static bool recover_session(const char *appdir, const char *id, const char *jailname);

/* The caller holds the app lock, so any remains belong to an interrupted run. */
static bool
app_idle(const char *appdir, const char *id)
{
	struct statfs *mounts;
	char jailname[128];
	if (!app_jail_name(jailname, sizeof(jailname), id) ||
	    !recover_session(appdir, id, jailname))
		return false;
	int count = getmntinfo(&mounts, MNT_NOWAIT);
	if (count <= 0)
		return false;
	for (int i = 0; i < count; i++) {
		const char *on = mounts[i].f_mntonname, *from = mounts[i].f_mntfromname;
		size_t length = strlen(appdir);
		if ((!strncmp(on, appdir, length) && (on[length] == '/' || !on[length])) ||
		    (!strncmp(from, appdir, length) && (from[length] == '/' || !from[length]))) {
			fprintf(stderr, "App has a live mount; administrator cleanup required: %s\n", on);
			return false;
		}
	}
	if (jail_getid(jailname) != -1 || errno != ENOENT) {
		fprintf(stderr, "App jail is active or jail state cannot be checked\n");
		return false;
	}
	char backend[PATH_MAX];
	struct stat st;
	if (snprintf(backend, sizeof(backend), "%s/%s", FBA_JAILDIR, jailname) >= (int)sizeof(backend) ||
	    lstat(backend, &st) == 0 || errno != ENOENT) {
		fprintf(stderr, "AppJail session requires administrator recovery before changing this app\n");
		return false;
	}
	return true;
}

static int open_quota_state(const char *, const char *, uid_t, gid_t);

static bool
prepare_state(const char *id, uid_t uid, gid_t gid, const char *root,
	char source[PATH_MAX], char target[PATH_MAX], bool limited)
{
	char parent[PATH_MAX];
	struct stat st;
	if (!ensure_directory(FBA_DATA, 0755) ||
	    snprintf(parent, sizeof(parent), FBA_DATA "/%u", (unsigned)uid) >=
	    (int)sizeof(parent) || !ensure_directory(parent, 0755) ||
	    snprintf(source, PATH_MAX, "%s/%s", parent, id) >= PATH_MAX ||
	    snprintf(target, PATH_MAX, "%s/.fba-state", root) >= PATH_MAX)
		return false;
	int fd = limited ? open_quota_state(source, id, uid, gid) :
	    open(source, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (limited && fd == -1) {
		fprintf(stderr, "App storage requires a mounted, quota-backed ZFS dataset; see the administrator setup guide\n");
		return false;
	}
	if (fd == -1 && errno == ENOENT) {
		if (!create_directory(source, 0700))
			return false;
		fd = open_owned_directory(AT_FDCWD, source);
		if (fd == -1)
			return false;
		if (fchown(fd, uid, gid) == -1) {
			close(fd);
			return false;
		}
	}
	bool safe = fd >= 0 && fstat(fd, &st) == 0 &&
	    st.st_uid == uid && (st.st_mode & 077) == 0;
	if (fd >= 0)
		close(fd);
	if (!safe || !ensure_directory(target, 0755)) {
		fprintf(stderr, "App data or state mountpoint has unsafe ownership or permissions\n");
		return false;
	}
	return true;
}

/* Lock files are never removed, so every process always locks the same inode. */
static int
open_lock(const char *name, int operation)
{
	struct stat st;
	if (*name == '\0' || strcmp(name, ".") == 0 || strcmp(name, "..") == 0 ||
	    strchr(name, '/') != NULL) {
		errno = EINVAL;
		return -1;
	}
	if (!ensure_directory("/var/db/fba", 0755))
		return -1;
	int parent = open("/var/db/fba", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (parent == -1)
		return -1;
	if (fstat(parent, &st) == -1 || st.st_uid != 0 || (st.st_mode & 022) != 0 ||
	    (mkdirat(parent, "locks", 0700) == -1 && errno != EEXIST)) {
		close(parent);
		return -1;
	}
	int directory = openat(parent, "locks", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	close(parent);
	if (directory == -1)
		return -1;
	if (fstat(directory, &st) == -1 || st.st_uid != 0 || (st.st_mode & 077) != 0) {
		close(directory);
		errno = EPERM;
		return -1;
	}
	int fd = openat(directory, name, O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
	close(directory);
	if (fd == -1)
		return -1;
	if (fstat(fd, &st) == -1 || !S_ISREG(st.st_mode) || st.st_uid != 0 ||
	    (st.st_mode & 077) != 0) {
		close(fd);
		errno = EPERM;
		return -1;
	}
	if (flock(fd, operation) == -1) {
		int saved_errno = errno;
		close(fd);
		errno = saved_errno;
		return -1;
	}
	return fd;
}

/* Held for a whole launch or change. Closing it, or exiting, releases it. */
static int
lock_app(const char *id)
{
	char name[160];
	if (!valid_id(id) || snprintf(name, sizeof(name), "app-%s", id) >= (int)sizeof(name)) {
		fprintf(stderr, "Invalid app ID\n");
		return -1;
	}
	int fd = open_lock(name, LOCK_EX | LOCK_NB);
	if (fd == -1 && errno == EWOULDBLOCK)
		fprintf(stderr, "%s is running or being changed; close it and try again\n", id);
	else if (fd == -1)
		fprintf(stderr, "Cannot lock %s: %s\n", id, strerror(errno));
	return fd;
}

/* Do not create lock files for names that were never installed. */
static int
lock_installed_app(const char *id)
{
	char appdir[PATH_MAX];
	struct stat st;
	if (!valid_id(id) || snprintf(appdir, sizeof(appdir), "%s/%s", FBA_DB, id) >= (int)sizeof(appdir) ||
	    lstat(appdir, &st) == -1) {
		fprintf(stderr, "App is not installed: %s\n", id);
		return -1;
	}
	return lock_app(id);
}

static int remove_entry(const char *, const struct stat *, int, struct FTW *);

#include "desktop.h"

static int
install_bundle(const char *filename, const char *publisher, const char *signature)
{
	Manifest m;
	EntryList list = {0};
	char staging[PATH_MAX], root[PATH_MAX], final[PATH_MAX];
	struct stat st;
	int rc = EX_SOFTWARE, bundlefd = -1, lockfd = -1;

	if (geteuid() != 0) {
		fprintf(stderr, "Install requires root; use the system authorization tool\n");
		return EX_NOPERM;
	}
	if ((bundlefd = snapshot_bundle(filename)) == -1 ||
	    (publisher != NULL && !verify_bundle(bundlefd, publisher, signature)) ||
	    !validate_archive(bundlefd, &m, &list) || !runtime_matches(&m) ||
	    (lockfd = lock_app(m.id)) == -1)
		goto done;
	if (!ensure_directory("/var/db/fba", 0755) ||
	    !ensure_directory(FBA_DB, 0755))
		goto done;
	if (snprintf(final, sizeof(final), "%s/%s", FBA_DB, m.id) >= (int)sizeof(final) ||
	    lstat(final, &st) == 0 || errno != ENOENT) {
		fprintf(stderr, "App is already installed or its path is unsafe: %s\n", m.id);
		rc = EX_UNAVAILABLE;
		goto done;
	}
	if (snprintf(staging, sizeof(staging), "%s/.fba-install-XXXXXX", FBA_DB) >=
	    (int)sizeof(staging) || mkdtemp(staging) == NULL) {
		perror("create staging directory");
		goto done;
	}
	if (snprintf(root, sizeof(root), "%s/root", staging) >= (int)sizeof(root) ||
	    !create_directory(root, 0755) || !extract_archive(bundlefd, root) ||
	    !validate_staging(root, &m) || !write_publisher(staging, publisher)) {
		nftw(staging, remove_entry, 32, FTW_DEPTH | FTW_PHYS | FTW_MOUNT);
		goto done;
	}
	if (interrupted || chmod(staging, 0755) == -1 || rename(staging, final) == -1) {
		perror("install app");
		nftw(staging, remove_entry, 32, FTW_DEPTH | FTW_PHYS | FTW_MOUNT);
		goto done;
	}
	if (m.gui && !write_launcher(final, &m))
		fprintf(stderr, "App installed. Run fba export-launcher %s as administrator to retry the desktop entry\n", m.id);
	printf("Installed %s %s\n", m.name, m.version);
	rc = 0;
done:
	if (bundlefd != -1)
		close(bundlefd);
	if (lockfd != -1)
		close(lockfd);
	entry_list_free(&list);
	return rc;
}

static int
update_bundle(const char *filename, const char *publisher, const char *signature)
{
	Manifest m, installed;
	EntryList list = {0};
	char appdir[PATH_MAX], root[PATH_MAX], staging[PATH_MAX] = "";
	char current[32], previous[32];
	int fd = -1, lockfd = -1, rc = EX_SOFTWARE;
	bool published = false;
	if (geteuid() != 0)
		return EX_NOPERM;
	if ((fd = snapshot_bundle(filename)) == -1 ||
	    (publisher != NULL && !verify_bundle(fd, publisher, signature)) ||
	    !validate_archive(fd, &m, &list) || !runtime_matches(&m) ||
	    (lockfd = lock_app(m.id)) == -1)
		goto done;
	if (snprintf(appdir, sizeof(appdir), "%s/%s", FBA_DB, m.id) >= (int)sizeof(appdir) ||
	    !installed_root(appdir, root, &installed) || strcmp(installed.id, m.id) != 0 ||
	    !read_selection(appdir, current, previous) || !app_idle(appdir, m.id) || !publisher_matches(appdir, publisher)) {
		fprintf(stderr, "Update requires the same installed app ID and publisher\n");
		rc = EX_NOINPUT;
		goto done;
	}
	if (strcmp(installed.version, m.version) == 0) {
		fprintf(stderr, "This version is already active\n");
		rc = EX_UNAVAILABLE;
		goto done;
	}
	if (snprintf(staging, sizeof(staging), "%s/revision-XXXXXX", appdir) >=
	    (int)sizeof(staging) || mkdtemp(staging) == NULL) {
		staging[0] = '\0';
		goto done;
	}
	if (!extract_archive(fd, staging) || !validate_staging(staging, &m) ||
	    chmod(staging, 0755) == -1 || interrupted ||
	    !write_selection(appdir, strrchr(staging, '/') + 1, current))
		goto done;
	published = true;
	if (!write_launcher(appdir, &m))
		fprintf(stderr, "App updated. Run fba export-launcher %s as administrator to retry the desktop entry\n", m.id);
	printf("Updated %s %s -> %s\n", m.id, installed.version, m.version);
	rc = 0;
done:
	if (!published && staging[0] != '\0' &&
	    nftw(staging, remove_entry, 32, FTW_DEPTH | FTW_PHYS | FTW_MOUNT) == -1)
		fprintf(stderr, "Could not remove update staging directory: %s\n", staging);
	if (fd != -1)
		close(fd);
	if (lockfd != -1)
		close(lockfd);
	entry_list_free(&list);
	return rc;
}

static int
rollback_app(const char *id)
{
	char appdir[PATH_MAX], root[PATH_MAX], current[32], previous[32];
	Manifest m;
	if (geteuid() != 0)
		return EX_NOPERM;
	if (lock_installed_app(id) == -1)
		return EX_TEMPFAIL;
	if (!valid_id(id) ||
	    snprintf(appdir, sizeof(appdir), "%s/%s", FBA_DB, id) >= (int)sizeof(appdir) ||
	    !installed_root(appdir, root, &m) || strcmp(m.id, id) != 0 ||
	    !app_idle(appdir, id) || !read_selection(appdir, current, previous) || previous[0] == '\0') {
		fprintf(stderr, "No valid previous deployment is available\n");
		return EX_NOINPUT;
	}
	int fd = open_owned_directory(AT_FDCWD, appdir);
	if (fd == -1)
		return EX_DATAERR;
	bool valid = read_deployment(fd, previous, &m);
	close(fd);
	if (!valid || strcmp(m.id, id) != 0 || !runtime_matches(&m) ||
	    !write_selection(appdir, previous, current))
		return EX_DATAERR;
	if (!write_launcher(appdir, &m))
		fprintf(stderr, "App rolled back. Run fba export-launcher %s as administrator to retry the desktop entry\n", id);
	printf("Rolled back %s to %s\n", id, m.version);
	return 0;
}

static int
remove_entry(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
	(void)st;
	(void)type;
	(void)ftw;
	return remove(path);
}

static int
uninstall_app(const char *id)
{
	char appdir[PATH_MAX];
	struct stat st;
	if (geteuid() != 0) {
		fprintf(stderr, "Uninstall requires root; use the system authorization tool\n");
		return EX_NOPERM;
	}
	if (lock_installed_app(id) == -1)
		return EX_TEMPFAIL;
	if (!valid_id(id) || snprintf(appdir, sizeof(appdir), "%s/%s", FBA_DB, id) >=
	    (int)sizeof(appdir) || lstat(appdir, &st) == -1 || !S_ISDIR(st.st_mode) ||
	    S_ISLNK(st.st_mode) || st.st_uid != 0) {
		fprintf(stderr, "App is not installed or its path is unsafe\n");
		return EX_NOINPUT;
	}
	char root[PATH_MAX];
	Manifest m;
	if (!installed_root(appdir, root, &m) || !app_idle(appdir, id) ||
	    strcmp(m.id, id) != 0) {
		fprintf(stderr, "Installed app metadata is invalid; refusing removal\n");
		return EX_DATAERR;
	}
	if (nftw(appdir, remove_entry, 32, FTW_DEPTH | FTW_PHYS | FTW_MOUNT) == -1) {
		perror("remove installed app");
		return EX_IOERR;
	}
	if (!remove_launcher(appdir, id))
		fprintf(stderr, "App uninstalled. Could not remove its desktop entry\n");
	printf("Uninstalled %s\n", id);
	return 0;
}

static int
list_apps(void)
{
	DIR *dir = opendir(FBA_DB);
	struct dirent *de;
	if (dir == NULL) {
		if (errno == ENOENT)
			return 0;
		perror(FBA_DB);
		return EX_IOERR;
	}
	while ((de = readdir(dir)) != NULL) {
		char path[PATH_MAX], root[PATH_MAX];
		Manifest m;
		if (de->d_name[0] == '.' || !valid_id(de->d_name))
			continue;
		if (snprintf(path, sizeof(path), "%s/%s", FBA_DB,
		    de->d_name) >= (int)sizeof(path) || !installed_root(path, root, &m) || strcmp(m.id, de->d_name) != 0)
			continue;
		printf("%-42s %-18s %s\n", m.id, m.version, m.name);
	}
	closedir(dir);
	return 0;
}

static void
report_network_exit(void)
{
	fprintf(stderr, "The app's Internet service closed unexpectedly\n");
	if (desktop_lifetime >= 0) {
		const char message[] = "FBA_NETWORK_FAILED\n";
		struct sigaction ignore = { .sa_handler = SIG_IGN }, saved;
		sigemptyset(&ignore.sa_mask);
		if (sigaction(SIGPIPE, &ignore, &saved) == 0) {
			(void)write(desktop_lifetime, message, sizeof(message) - 1);
			sigaction(SIGPIPE, &saved, NULL);
		}
	}
}

/* On cancellation or broker failure, give the app time to stop. */
static int
wait_process(pid_t pid, time_t grace, pid_t *broker)
{
	int wstatus;
	bool asked = false, broker_failed = false;
	struct timespec started = { 0 };
	for (;;) {
		desktop_cancelled();
		if (broker && *broker > 0) {
			pid_t result = waitpid(*broker, NULL, WNOHANG);
			if (result == *broker || (result == -1 && errno == ECHILD)) {
				*broker = 0;
				broker_failed = true;
			}
		}
		if (interrupted || broker_failed) {
			struct timespec now;
			clock_gettime(CLOCK_MONOTONIC, &now);
			if (grace > 0 && !asked) {
				kill(pid, SIGTERM);
				started = now;
				asked = true;
			} else if (grace == 0 || now.tv_sec - started.tv_sec >= grace)
				kill(pid, SIGKILL);
		}
		pid_t result = waitpid(pid, &wstatus, WNOHANG);
		if (result == pid)
			break;
		if (result == -1 && errno != EINTR)
			return -1;
		struct timespec pause = { .tv_nsec = 50000000 };
		nanosleep(&pause, NULL);
	}
	if (broker_failed) {
		report_network_exit();
		return EX_UNAVAILABLE;
	}
	if (WIFEXITED(wstatus))
		return WEXITSTATUS(wstatus);
	if (WIFSIGNALED(wstatus))
		return 128 + WTERMSIG(wstatus);
	return -1;
}

static int
wait_child(pid_t pid)
{
	return wait_process(pid, 0, NULL);
}

static int
run_command(const char *path, char *const argv[], char *const envp[])
{
	pid_t pid = fork();
	if (pid == -1) {
		perror(path);
		return -1;
	}
	if (pid == 0) {
		closefrom(3);
		char *clean_env[] = { "PATH=/usr/bin:/bin:/usr/sbin:/sbin", "LANG=C", NULL };
		execve(path, argv, envp != NULL ? envp : clean_env);
		perror(path);
		_exit(127);
	}
	return wait_child(pid);
}

static int
run_jailed(int jid, const Manifest *m, const char *username, uid_t uid, gid_t gid,
	char *const envp[], pid_t *broker)
{
	pid_t pid = fork();
	if (pid == -1)
		return -1;
	if (pid == 0) {
		closefrom(3);
		if (initgroups(username, gid) == -1 || jail_attach(jid) == -1 ||
		    setgid(gid) == -1 || setuid(uid) == -1 || getuid() == 0 || geteuid() == 0 ||
		    chdir("/.fba-state") == -1) {
			perror("enter app sandbox and drop credentials");
			_exit(EX_NOPERM);
		}
		struct rlimit core = { 0, 0 };
		if (setrlimit(RLIMIT_CORE, &core) == -1) {
			perror("disable sandbox core dumps");
			_exit(EX_OSERR);
		}
		struct rlimit files;
		if (getrlimit(RLIMIT_NOFILE, &files) == -1) {
			perror("read sandbox file descriptor limit");
			_exit(EX_OSERR);
		}
		if (files.rlim_max == RLIM_INFINITY || files.rlim_max > MAX_APP_OPEN_FILES)
			files.rlim_max = MAX_APP_OPEN_FILES;
		if (files.rlim_cur == RLIM_INFINITY || files.rlim_cur > files.rlim_max)
			files.rlim_cur = files.rlim_max;
		if (setrlimit(RLIMIT_NOFILE, &files) == -1) {
			perror("limit sandbox file descriptors");
			_exit(EX_OSERR);
		}
		/* A stop request that arrived before exec must not be lost to our handler. */
		if (interrupted)
			_exit(128 + interrupted);
		char *argv[] = { (char *)m->command, NULL };
		execve(m->command, argv, envp);
		perror(m->command);
		_exit(EX_UNAVAILABLE);
	}
	return wait_process(pid, APP_STOP_SECONDS, broker);
}

static bool
valid_gui_token(const char *token)
{
	if (token == NULL || strlen(token) != 32)
		return false;
	for (const char *p = token; *p; p++)
		if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f')))
			return false;
	return true;
}

static bool
prepare_gui(const char *root, const char *state, const char *token, uid_t uid, const Manifest *m, bool writable_documents)
{
	char session[PATH_MAX], path[PATH_MAX], link[PATH_MAX], target[96];
	struct stat st;
	const char *prefix = m->wayland ? "session" : "x11";
	if (!valid_gui_token(token) ||
		snprintf(session, sizeof(session), "%s/%s-%s", state, prefix, token) >= (int)sizeof(session))
		return false;
	struct { const char *name; bool required; bool regular; } endpoints[] = {
		{ "ready", true, true }, { "wayland-1", m->wayland, false },
		{ "X0", !m->wayland, false }, { "authority", !m->wayland, true },
		{ "portal", m->file_open, false }, { "xdg-bus", m->file_open || writable_documents, false },
		{ "xdg-ready", m->file_open || writable_documents, true }, { "save-portal", m->file_save, false }, { "bus", m->notifications || m->accessibility, false },
		{ "a11y", m->accessibility, false }
	};
	bool ready = false;
	for (int i = 0; i < 300 && !interrupted && !desktop_cancelled(); i++) {
		ready = lstat(session, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == uid && (st.st_mode & 077) == 0;
		for (size_t j = 0; ready && j < sizeof(endpoints) / sizeof(endpoints[0]); j++) {
			if (!endpoints[j].required) continue;
			ready = snprintf(path, sizeof(path), "%s/%s", session, endpoints[j].name) < (int)sizeof(path) &&
				lstat(path, &st) == 0 && st.st_uid == uid && (st.st_mode & 077) == 0 &&
				(endpoints[j].regular ? S_ISREG(st.st_mode) : S_ISSOCK(st.st_mode));
		}
		if (ready) break;
		struct timespec pause = { .tv_nsec = 100000000 };
		nanosleep(&pause, NULL);
	}
	if (!ready) {
		fprintf(stderr, "Private desktop services are unavailable or unsafe\n");
		return false;
	}
	const char *links[] = { ".fba-session", ".fba-x11" };
	for (size_t i = 0; i < (m->wayland ? 1U : 2U); i++) {
		if (snprintf(link, sizeof(link), "%s/%s", root, links[i]) >= (int)sizeof(link))
			return false;
		if (lstat(link, &st) == 0) {
			if (!S_ISLNK(st.st_mode) || st.st_uid != 0 || unlink(link) == -1)
				return false;
		} else if (errno != ENOENT) return false;
		snprintf(target, sizeof(target), "/.fba-state/%s-%s", prefix, token);
		if (symlink(target, link) == -1) return false;
	}
	return true;
}

enum NetworkPhase { NETWORK_RESERVED, NETWORK_CREATING, NETWORK_TAGGED };
static bool record_session(const char *, const char *, int, enum NetworkPhase, bool);
static bool read_recorded_leases(bool *);

#include "permissions.h"
#include "access.h"
#include "limits.h"

#define FBA_DOCUMENTS "/var/db/fba/documents"

static bool
prepare_document_mount(const char *jail, uid_t uid, gid_t gid, char path[PATH_MAX])
{
	struct stat st;
	char mountpoint[PATH_MAX];
	if (lstat(FBA_PREFIX "/etc/fba/writable-documents", &st) == -1)
		return errno == ENOENT;
	if (!S_ISREG(st.st_mode) || st.st_uid != 0 || (st.st_mode & 022) ||
	    !ensure_directory(FBA_DOCUMENTS, 0711) ||
	    snprintf(mountpoint, sizeof(mountpoint), FBA_DOCUMENTS "/%s", jail) >= (int)sizeof(mountpoint))
		return false;
	int parent = open_owned_directory(AT_FDCWD, FBA_DOCUMENTS);
	if (parent == -1)
		return false;
	if (mkdirat(parent, jail, 0700) == -1) {
		close(parent);
		return false;
	}
	int directory = open_owned_directory(parent, jail);
	bool ok = directory != -1 && fchown(directory, uid, gid) == 0;
	if (directory != -1)
		close(directory);
	if (ok)
		strlcpy(path, mountpoint, PATH_MAX);
	else
		unlinkat(parent, jail, AT_REMOVEDIR);
	close(parent);
	return ok;
}

/* The installed app directory survives updates and is replaced on reinstall. */
static bool
document_identity(const char *appdir, char identity[33])
{
	int directory = open_owned_directory(AT_FDCWD, appdir);
	if (directory == -1)
		return false;
	int fd = openat(directory, "document-identity", O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	bool ok = false;
	if (fd == -1 && errno == ENOENT) {
		unsigned char random[16];
		arc4random_buf(random, sizeof(random));
		for (size_t i = 0; i < sizeof(random); i++)
			snprintf(identity + i * 2, 3, "%02x", random[i]);
		fd = openat(directory, "document-identity",
		    O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
		ok = fd != -1 && write(fd, identity, 32) == 32 && fsync(fd) == 0 && fsync(directory) == 0;
		if (!ok && fd != -1)
			unlinkat(directory, "document-identity", 0);
	} else if (fd != -1) {
		struct stat st;
		ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 && !(st.st_mode & 077) &&
		    st.st_size == 32 && read(fd, identity, 32) == 32;
		identity[32] = '\0';
		ok = ok && valid_gui_token(identity);
	}
	if (fd != -1)
		close(fd);
	close(directory);
	return ok;
}

static bool
prepare_document_target(const char *root)
{
	int directory = open_owned_directory(AT_FDCWD, root);
	if (directory == -1)
		return false;
	int mountpoint = -1;
	if (mkdirat(directory, ".fba-documents", 0755) == 0 || errno == EEXIST)
		mountpoint = open_owned_directory(directory, ".fba-documents");
	close(directory);
	if (mountpoint == -1)
		return false;
	close(mountpoint);
	return true;
}

static bool
mount_documents(char *source, const char *root)
{
	char target[PATH_MAX];
	if (snprintf(target, sizeof(target), "%s/.fba-documents", root) >= (int)sizeof(target))
		return false;
	struct statfs *mounts;
	int count = getmntinfo(&mounts, MNT_NOWAIT);
	for (int i = 0; i < count; i++) {
		if (!strcmp(mounts[i].f_mntonname, source) &&
		    !strcmp(mounts[i].f_fstypename, "fusefs") &&
		    !strcmp(mounts[i].f_mntfromname, "fba-documents")) {
			char *args[] = { "/sbin/mount", "-t", "nullfs", "-o",
			    "rw,nosuid,noexec,nocache", source, target, NULL };
			return run_command(args[0], args, NULL) == 0;
		}
	}
	return false;
}

#include "backend.h"

static int
run_app(const char *id, const char *username, const char *gui_token)
{
	char appdir[PATH_MAX], root[PATH_MAX];
	char jailname[128], documents[PATH_MAX] = "", document_id[33] = "";
	Manifest m;
	struct passwd *pw;
	bool mounted = false, clean = true, limits_recorded = false;
	char state_source[PATH_MAX], state_target[PATH_MAX], device_target[PATH_MAX] = "", device_ruleset[16] = "";
	int exit_code = EX_SOFTWARE, jid = -1;
	AppNetwork net = { .tap_fd = -1 };
	AppBackend backend = { 0 };

	if (geteuid() != 0) {
		fprintf(stderr, "Run requires root; use the system authorization tool\n");
		return EX_NOPERM;
	}
	if (lock_installed_app(id) == -1)
		return EX_TEMPFAIL;
	if (!valid_id(id) || (pw = getpwnam(username)) == NULL || pw->pw_uid == 0) {
		fprintf(stderr, "Choose an existing unprivileged user account\n");
		return EX_USAGE;
	}
	if (snprintf(appdir, sizeof(appdir), "%s/%s", FBA_DB, id) >= (int)sizeof(appdir) ||
	    !installed_root(appdir, root, &m) || strcmp(id, m.id) != 0 ||
	    !app_idle(appdir, id) || !runtime_matches(&m)) {
		fprintf(stderr, "App is not installed or its image is invalid\n");
		return EX_NOINPUT;
	}
	uint32_t denied;
	if (!read_permissions(appdir, pw->pw_uid, &denied)) {
		fprintf(stderr, "App permission settings are invalid; refusing launch\n");
		return EX_DATAERR;
	}
	restrict_permissions(&m, denied);
	if (!app_jail_name(jailname, sizeof(jailname), id))
		return EX_USAGE;
	if (m.gui != (gui_token != NULL)) {
		fprintf(stderr, "GUI apps require ordinary-user fba run and a dedicated nested display\n");
		return EX_USAGE;
	}
	int limited = resource_limits_enabled();
	if (limited < 0) {
		fprintf(stderr, "Invalid administrator resource limits configuration\n");
		return EX_CONFIG;
	}
	if (m.network && !network_preflight(&net, jailname, id))
		return EX_UNAVAILABLE;
	if (!m.network && !record_session(jailname, id, -1, NETWORK_RESERVED, false)) {
		fprintf(stderr, "Could not record the app session\n");
		network_stop(&net, jailname);
		return EX_IOERR;
	}
	if (!backend_prepare(&backend, jailname, root)) goto cleanup;
	strlcpy(root, backend.root, sizeof(root));
	if (m.gui && m.file_save && (!prepare_document_mount(jailname, pw->pw_uid, pw->pw_gid, documents) ||
	    (documents[0] && (!prepare_document_target(backend.root) || !document_identity(appdir, document_id))))) {
		fprintf(stderr, "Could not prepare the private document mount\n");
		goto cleanup;
	}
	if (!prepare_state(id, pw->pw_uid, pw->pw_gid, root, state_source, state_target, limited > 0))
		goto cleanup;
	if (m.gui) {
		printf("FBA_SESSION {\"id\":\"%s\",\"uid\":%u,\"wayland\":%s,\"gpu\":%s,\"file_open\":%s,\"file_save\":%s,\"notifications\":%s,\"accessibility\":%s,\"document_mount\":\"%s\",\"document_identity\":\"%s\"}\n",
			m.id, (unsigned)pw->pw_uid, m.wayland ? "true" : "false", m.gpu ? "true" : "false",
			m.file_open ? "true" : "false", m.file_save ? "true" : "false", m.notifications ? "true" : "false", m.accessibility ? "true" : "false", documents, document_id);
		if (fflush(stdout) != 0 || (desktop_lifetime = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3)) == -1 ||
			dup2(STDERR_FILENO, STDOUT_FILENO) == -1 ||
			!prepare_gui(root, state_source, gui_token, pw->pw_uid, &m, documents[0] != '\0'))
			goto cleanup;
	}
	if (snprintf(device_target, sizeof(device_target), "%s/dev", root) >= (int)sizeof(device_target) ||
		!ensure_directory(device_target, 0755))
		goto cleanup;
	char audio_device[64] = "", camera_device[64] = "";
	int gpu_count = prepare_devices(device_target, &m, username, pw->pw_uid, pw->pw_gid,
		device_ruleset, audio_device, camera_device);
	if (gpu_count < 0) {
		fprintf(stderr, "Could not prepare private app devices\n");
		goto cleanup;
	}
	char *mount_argv[] = { "/sbin/mount", "-t", "nullfs", "-o", "rw,nosuid",
	    state_source, state_target, NULL };
	mounted = true;
	if (run_command(mount_argv[0], mount_argv, NULL) != 0)
		goto cleanup;
	if (documents[0] && !mount_documents(documents, root)) {
		fprintf(stderr, "Could not mount the private document view\n");
		goto cleanup;
	}
	if (m.network && (!write_network_resolver(&net, root) || !network_start(&net, jailname, id))) {
		fprintf(stderr, "Could not prepare the isolated app network\n");
		goto cleanup;
	}
	jid = backend_start(&backend);
	if (jid == -1 || interrupted) {
		fprintf(stderr, "Could not create app jail: %s\n", jail_errmsg);
		goto cleanup;
	}
	if (limited > 0) {
		if (!jail_limits_available(jailname)) {
			fprintf(stderr, "App jail resource limits require RACCT and a jail name without pre-existing RCTL rules\n");
			goto cleanup;
		}
		if (!record_session(jailname, id, m.network ? net.lease : -1,
		    m.network ? NETWORK_TAGGED : NETWORK_RESERVED, true))
			goto cleanup;
		limits_recorded = true;
		if (!apply_jail_limits(jailname, false))
			goto cleanup;
	}
	char *move_interface[] = { "/sbin/ifconfig", net.guest, "vnet", jailname, NULL };
	if (m.network) {
		net.moved = run_command(move_interface[0], move_interface, NULL) == 0;
	}
	if (m.network && (!net.moved || (net.lease == USER_NETWORK_LEASE &&
	    !start_user_network(&net, pw)) || !network_in_jail(jid, &net))) {
		fprintf(stderr, "Could not configure the isolated app network\n");
		goto cleanup;
	}
	fprintf(stderr, "Internet %s; GPU render nodes %d for %s\n",
	    m.network ? "permitted" : "disabled", gpu_count, m.id);
	const char *term = getenv("TERM");
	char term_env[128] = "TERM=dumb";
	if (term != NULL && safe_text(term) && strlen(term) < sizeof(term_env) - 5)
		snprintf(term_env, sizeof(term_env), "TERM=%s", term);
	char user_env[160], logname_env[160];
	snprintf(user_env, sizeof(user_env), "USER=%s", pw->pw_name);
	snprintf(logname_env, sizeof(logname_env), "LOGNAME=%s", pw->pw_name);
	char audio_env[96], camera_env[96];
	snprintf(audio_env, sizeof(audio_env), "FBA_AUDIO_DEVICE=%s", audio_device);
	snprintf(camera_env, sizeof(camera_env), "FBA_CAMERA_DEVICE=%s", camera_device);
	char *envp[48] = { "PATH=/usr/local/bin:/usr/bin:/bin",
		"LD_LIBRARY_PATH=/usr/local/lib:/usr/lib:/lib", "HOME=/.fba-state", "TMPDIR=/.fba-state", "LANG=C.UTF-8",
		"XDG_CONFIG_HOME=/.fba-state/config", "XDG_DATA_HOME=/.fba-state/data",
		"XDG_CACHE_HOME=/.fba-state/cache", "XDG_STATE_HOME=/.fba-state/state",
		"TERMINFO=/usr/share/terminfo", term_env, user_env, logname_env,
		m.network ? "FBA_NETWORK=internet" : "FBA_NETWORK=none",
		!m.gpu ? "FBA_GPU=none" : gpu_count ? "FBA_GPU=render-nodes" : "FBA_GPU=unavailable",
		gpu_count ? "LIBGL_ALWAYS_SOFTWARE=0" : "LIBGL_ALWAYS_SOFTWARE=1",
		"DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent", audio_env, camera_env,
		!m.audio_playback && !m.audio_record ? "FBA_AUDIO=none" : !audio_device[0] ? "FBA_AUDIO=unavailable" :
		m.audio_playback && m.audio_record ? "FBA_AUDIO=duplex" : m.audio_playback ? "FBA_AUDIO=playback" : "FBA_AUDIO=record",
		!m.camera ? "FBA_CAMERA=none" : camera_device[0] ? "FBA_CAMERA=permitted" : "FBA_CAMERA=unavailable", NULL };
	size_t n = 0;
	while (envp[n]) n++;
	if (m.gui) {
		envp[n++] = "XDG_RUNTIME_DIR=/.fba-session";
		envp[n++] = "XLOCALEDIR=/usr/local/lib/X11/locale";
		envp[n++] = m.wayland ? "WAYLAND_DISPLAY=wayland-1" : "DISPLAY=:0";
		envp[n++] = m.wayland ? "WINIT_UNIX_BACKEND=wayland" : "WINIT_UNIX_BACKEND=x11";
		if (!m.wayland) {
			envp[n++] = "XAUTHORITY=/.fba-x11/authority";
			envp[n++] = "LIBGL_DRI3_DISABLE=1";
		}
		envp[n++] = m.file_save ? "FBA_SAVE_PORTAL_SOCKET=/.fba-session/save-portal" : "FBA_SAVE_PORTAL_SOCKET=";
		envp[n++] = m.file_open ? "FBA_PORTAL_SOCKET=/.fba-session/portal" : "FBA_PORTAL_SOCKET=";
		if (m.file_open || documents[0])
			envp[n++] = "GTK_USE_PORTAL=1";
		envp[n++] = (m.file_open || documents[0]) ? "DBUS_SESSION_BUS_ADDRESS=unix:path=/.fba-session/xdg-bus" :
		    (m.notifications || m.accessibility) ? "DBUS_SESSION_BUS_ADDRESS=unix:path=/.fba-session/bus" :
		    "DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent";
		envp[n++] = m.accessibility ? "AT_SPI_BUS_ADDRESS=unix:path=/.fba-session/a11y" : "AT_SPI_BUS_ADDRESS=unix:path=/nonexistent";
	}
	envp[n] = NULL;
	exit_code = run_jailed(jid, &m, username, pw->pw_uid, pw->pw_gid, envp, &net.broker);
	if (interrupted)
		exit_code = 128 + interrupted;
cleanup:
	stop_user_network(&net);
	if (desktop_lifetime >= 0) {
		close(desktop_lifetime);
		desktop_lifetime = -1;
	}
	interrupted = 0;
	signal(SIGINT, SIG_IGN);
	signal(SIGTERM, SIG_IGN);
	signal(SIGHUP, SIG_IGN);
	if (net.lease == USER_NETWORK_LEASE && net.moved) {
		/* Reclaim the TAP before VNET teardown can defer its return to the host. */
		char *reclaim[] = { "/sbin/ifconfig", net.guest, "-vnet", jailname, NULL };
		if (run_command(reclaim[0], reclaim, NULL) != 0) {
			fprintf(stderr, "Could not reclaim the app TAP; administrator recovery required\n");
			exit_code = EX_OSERR;
			clean = false;
		}
	}
	if (!backend_stop(&backend)) {
		fprintf(stderr, "Could not stop AppJail session %s; resources retained for administrator recovery\n", jailname);
		return EX_OSERR;
	}
	if (limits_recorded && !apply_jail_limits(jailname, true)) {
		fprintf(stderr, "App jail resource limits remain; administrator recovery required\n");
		exit_code = EX_OSERR;
		clean = false;
	}
	if (documents[0] && !release_documents(root, jailname)) {
		fprintf(stderr, "FBA document cleanup failed; administrator recovery required\n");
		exit_code = EX_OSERR;
		clean = false;
	}
	if (!network_stop(&net, jailname)) {
		fprintf(stderr, "FBA network cleanup failed; administrator recovery required\n");
		exit_code = EX_OSERR;
		clean = false;
	}
	if (device_target[0]) {
		interrupted = 0;
		signal(SIGINT, SIG_IGN);
		signal(SIGTERM, SIG_IGN);
		signal(SIGHUP, SIG_IGN);
		struct statfs *mounts;
		int count = getmntinfo(&mounts, MNT_NOWAIT);
		if (count <= 0)
			exit_code = EX_OSERR;
		for (int i = 0; i < count; i++) {
			if (strcmp(mounts[i].f_mntonname, device_target) != 0 &&
			    (!mounted || strcmp(mounts[i].f_mntonname, state_target) != 0))
				continue;
			char *umount_argv[] = { "/sbin/umount", mounts[i].f_mntonname, NULL };
			if (run_command(umount_argv[0], umount_argv, NULL) != 0) {
				fprintf(stderr, "App resource remains mounted: %s\n", mounts[i].f_mntonname);
				exit_code = EX_OSERR;
				clean = false;
			}
		}
	}
	if (device_ruleset[0]) {
		struct statfs *remaining;
		int count = getmntinfo(&remaining, MNT_NOWAIT);
		bool active = count <= 0;
		for (int i = 0; i < count; i++)
			if (!strcmp(remaining[i].f_mntonname, device_target))
				active = true;
		char *remove[] = { "/sbin/devfs", "rule", "-s", device_ruleset, "delset", NULL };
		if (active || run_command(remove[0], remove, NULL) != 0) {
			fprintf(stderr, "Private device ruleset %s retained; administrator recovery required\n", device_ruleset);
			exit_code = EX_OSERR;
		}
	}
	if (!backend_release(&backend)) {
		fprintf(stderr, "AppJail image mount or metadata remains; administrator recovery required\n");
		exit_code = EX_OSERR;
		clean = false;
	}
	/* Keep the record after a failed cleanup so the next launch can retry it. */
	if (clean && !forget_session(jailname)) {
		fprintf(stderr, "Could not remove the app session record\n");
		exit_code = EX_OSERR;
	}
	return exit_code < 0 ? EX_SOFTWARE : exit_code;
}

static int
run_helper(const char *id, const char *user, const char *token)
{
	pid_t parent = getppid();
	int sig = SIGTERM;
	if (parent == 1 || procctl(P_PID, 0, PROC_PDEATHSIG_CTL, &sig) == -1 || getppid() != parent)
		return EX_OSERR;
	return run_app(id, user, token);
}

static int
desktop_helper(int argc, char **argv)
{
	const char *caller = getenv("PKEXEC_UID");
	if (getuid() != 0 || geteuid() != 0 || caller == NULL || *caller == '\0' ||
	    strspn(caller, "0123456789") != strlen(caller)) {
		fprintf(stderr, "This action requires desktop authorization\n");
		return EX_NOPERM;
	}
	errno = 0;
	unsigned long long value = strtoull(caller, NULL, 10);
	uid_t uid = (uid_t)value;
	if (errno != 0 || uid == 0 || (unsigned long long)uid != value)
		return EX_NOPERM;
	struct passwd *pw = getpwuid(uid);
	if (pw == NULL)
		return EX_NOUSER;
	if (argc == 5 && strcmp(argv[1], "permission") == 0)
		return set_app_permission(argv[2], argv[3], argv[4], uid);
	if (argc == 3 && strcmp(argv[1], "uninstall") == 0)
		return uninstall_app(argv[2]);
	if (argc == 4 && strcmp(argv[1], "launch") == 0 && valid_gui_token(argv[2])) {
		char user[256];
		if (strlcpy(user, pw->pw_name, sizeof(user)) >= sizeof(user))
			return EX_NOUSER;
		return run_helper(argv[3], user, argv[2]);
	}
	return EX_USAGE;
}

int
main(int argc, char **argv)
{
	struct sigaction sa = { .sa_handler = on_signal };
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	const char *name = strrchr(argv[0], '/');
	name = name != NULL ? name + 1 : argv[0];
	if (strcmp(name, "fba-desktop-helper") == 0)
		return desktop_helper(argc, argv);
	if (strcmp(name, "fba-session-child") == 0) {
		if (argc < 2 || argv[1][0] != '/' || getuid() == 0 || getuid() != geteuid() || getgid() != getegid()) {
			fprintf(stderr, "Desktop child supervision requires an ordinary user and an absolute executable\n");
			return EX_NOPERM;
		}
		pid_t parent = getppid();
		int sig = SIGTERM;
		if (parent == 1 || procctl(P_PID, 0, PROC_PDEATHSIG_CTL, &sig) == -1 || getppid() != parent)
			return EX_OSERR;
		execv(argv[1], &argv[1]);
		perror("desktop service");
		return EX_UNAVAILABLE;
	}
	if (strcmp(name, "fba-permissions-helper") == 0) {
		const char *caller = getenv("DOAS_USER");
		if (argc != 4 || getuid() != 0 || geteuid() != 0 || caller == NULL || *caller == '\0') {
			fprintf(stderr, "Permission changes require native doas authorization\n");
			return EX_NOPERM;
		}
		struct passwd *pw = getpwnam(caller);
		return pw == NULL ? EX_NOUSER : set_app_permission(argv[1], argv[2], argv[3], pw->pw_uid);
	}
	if (argc == 3 && strcmp(argv[1], "app-permissions") == 0)
		return print_app_permissions(argv[2]);
	if (argc == 3 && strcmp(argv[1], "export-launcher") == 0)
		return export_launcher(argv[2]);
	if ((argc == 3 || (argc == 4 && strcmp(argv[2], "--desktop") == 0)) &&
	    strcmp(argv[1], "about") == 0) {
		const char *id = argv[argc - 1];
		if (getuid() == 0 || getuid() != geteuid() || !valid_id(id))
			return EX_NOPERM;
		execl(FBA_PREFIX "/bin/python3", "python3", FBA_PREFIX "/libexec/fba-about.py",
		    id, argc == 4 ? "--desktop" : NULL, NULL);
		perror("FBA About panel is unavailable");
		return EX_UNAVAILABLE;
	}
	if (strcmp(name, "fba-run-helper") == 0) {
		const char *user = getenv("DOAS_USER");
		bool gui = argc == 4 && strcmp(argv[1], "--gui") == 0 && valid_gui_token(argv[2]);
		if ((argc != 2 && !gui) || getuid() != 0 || geteuid() != 0 || user == NULL || *user == '\0') {
			fprintf(stderr, "Run helper requires native doas authorization and an installed app ID\n");
			return EX_NOPERM;
		}
		return run_helper(gui ? argv[3] : argv[1], user, gui ? argv[2] : NULL);
	}
	if ((argc == 3 || (argc == 5 && strcmp(argv[3], "--output") == 0)) && strcmp(argv[1], "build") == 0) {
		if (geteuid() == 0) {
			fprintf(stderr, "Build app source as an ordinary user\n");
			return EX_NOPERM;
		}
		if (argc == 5)
			execl(FBA_PREFIX "/bin/python3", "python3", FBA_PREFIX "/libexec/fba-build.py", argv[2], "--output", argv[4], NULL);
		else
			execl(FBA_PREFIX "/bin/python3", "python3", FBA_PREFIX "/libexec/fba-build.py", argv[2], NULL);
		perror("FBA build tools are unavailable");
		return EX_UNAVAILABLE;
	}
	if (argc == 3 && (strcmp(argv[1], "run") == 0 || strcmp(argv[1], "launch") == 0) && geteuid() != 0) {
		bool desktop = strcmp(argv[1], "launch") == 0;
		if (!valid_id(argv[2]))
			return EX_USAGE;
		char appdir[PATH_MAX], root[PATH_MAX];
		Manifest m;
		if (snprintf(appdir, sizeof(appdir), "%s/%s", FBA_DB, argv[2]) >= (int)sizeof(appdir) ||
		    !installed_root(appdir, root, &m) || strcmp(m.id, argv[2]) != 0)
			return EX_NOINPUT;
		if (m.gui) {
			execl(FBA_PREFIX "/bin/python3", "python3", FBA_PREFIX "/libexec/fba-gui.py",
			    argv[2], desktop ? "--desktop" : NULL, NULL);
			perror("FBA graphical launcher is unavailable");
			return EX_UNAVAILABLE;
		}
		if (desktop)
			return EX_USAGE;
		execl(FBA_PREFIX "/bin/doas", "doas", FBA_PREFIX "/libexec/fba-run-helper", argv[2], NULL);
		perror("native FBA authorization is unavailable");
		return EX_UNAVAILABLE;
	}
	if (argc == 3 && strcmp(argv[1], "info") == 0) {
		Manifest m;
		EntryList list = {0};
		int fd = snapshot_bundle(argv[2]);
		if (fd == -1 || !validate_archive(fd, &m, &list)) {
			if (fd != -1)
				close(fd);
			entry_list_free(&list);
			return EX_DATAERR;
		}
		close(fd);
		print_info(&m, argv[2]);
		entry_list_free(&list);
		return 0;
	}
	if (argc == 7 && strcmp(argv[2], "--key") == 0 &&
	    strcmp(argv[4], "--signature") == 0) {
		if (strcmp(argv[1], "install") == 0)
			return install_bundle(argv[6], argv[3], argv[5]);
		if (strcmp(argv[1], "update") == 0)
			return update_bundle(argv[6], argv[3], argv[5]);
		if (strcmp(argv[1], "verify") == 0) {
			int fd = snapshot_bundle(argv[6]);
			bool ok = fd != -1 && verify_bundle(fd, argv[3], argv[5]);
			if (fd != -1)
				close(fd);
			if (ok)
				printf("Verified publisher %s\n", argv[3]);
			return ok ? 0 : EX_DATAERR;
		}
	}
	if (argc == 4 && strcmp(argv[2], "--allow-unsigned") == 0) {
		fprintf(stderr, "WARNING: installing development content without a publisher signature\n");
		if (strcmp(argv[1], "install") == 0)
			return install_bundle(argv[3], NULL, NULL);
		if (strcmp(argv[1], "update") == 0)
			return update_bundle(argv[3], NULL, NULL);
	}
	if (argc == 3 && strcmp(argv[1], "rollback") == 0)
		return rollback_app(argv[2]);
	if (argc == 2 && strcmp(argv[1], "list") == 0)
		return list_apps();
	if (argc == 5 && strcmp(argv[1], "run") == 0 && strcmp(argv[2], "--user") == 0)
		return run_app(argv[4], argv[3], NULL);
	if (argc == 3 && strcmp(argv[1], "uninstall") == 0)
		return uninstall_app(argv[2]);
	usage();
	return EX_USAGE;
}
