#define _WITH_GETLINE
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <archive.h>
#include <archive_entry.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <libgen.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <sysexits.h>
#include <unistd.h>
#include <ucl.h>
#include <pwd.h>

#define FBA_DB "/var/db/fba/apps"
#define MAX_MANIFEST (64 * 1024)
#define MAX_ENTRIES 100000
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
static bool capture_command(const char *, char *const [], char *, size_t, int *);
static bool valid_interface(const char *);

static void
on_signal(int sig)
{
	(void)sig;
	interrupted = 1;
}

static void
usage(void)
{
	fprintf(stderr,
	    "Usage:\n"
	    "  fba info <bundle.fba>\n"
	    "  fba install <bundle.fba>\n"
	    "  fba list\n"
	    "  fba run --user <account> <app-id>\n"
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
	if (obj == NULL || ucl_object_type(obj) != UCL_STRING ||
	    (s = ucl_object_tostring(obj)) == NULL || !safe_text(s) ||
	    strlen(s) >= cap) {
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
	const ucl_object_t *top, *obj, *runtime, *permissions, *array;
	int64_t version;
	ucl_object_iter_t it = NULL;
	const ucl_object_t *item;
	bool network;
	char path[PATH_MAX];

	memset(m, 0, sizeof(*m));
	parser = ucl_parser_new(UCL_PARSER_NO_FILEVARS | UCL_PARSER_NO_TIME |
	    UCL_PARSER_NO_IMPLICIT_ARRAYS);
	if (parser == NULL || !ucl_parser_add_chunk(parser,
	    (const unsigned char *)data, len)) {
		fprintf(stderr, "Invalid manifest JSON: %s\n",
		    parser ? ucl_parser_get_error(parser) : "out of memory");
		if (parser != NULL)
			ucl_parser_free(parser);
		return false;
	}
	top = ucl_parser_get_object(parser);
	if (top == NULL || ucl_object_type(top) != UCL_OBJECT) {
		fprintf(stderr, "Manifest root must be a JSON object\n");
		ucl_parser_free(parser);
		return false;
	}
	obj = field(top, "format");
	if (obj == NULL || ucl_object_type(obj) != UCL_STRING ||
	    strcmp(ucl_object_tostring(obj), "fba") != 0) {
		fprintf(stderr, "Unsupported bundle format\n");
		goto fail;
	}
	obj = field(top, "format_version");
	if (obj == NULL || !ucl_object_toint_safe(obj, &version) || version != 1) {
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
	while ((item = ucl_object_iterate(array, &it, true)) != NULL) {
		if (ucl_object_type(item) != UCL_STRING ||
		    strcmp(ucl_object_tostring(item), "inherited-terminal") != 0) {
			fprintf(stderr, "Only the inherited terminal device is supported\n");
			goto fail;
		}
	}
	ucl_parser_free(parser);
	return true;
fail:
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
validate_archive(const char *filename, Manifest *manifest, EntryList *list)
{
	struct archive *a = NULL;
	struct archive_entry *entry;
	char *manifest_data = NULL;
	size_t manifest_len = 0;
	uint64_t total = 0;
	bool found_manifest = false, ok = false;
	int r;

	a = archive_read_new();
	if (a == NULL)
		goto done;
	archive_read_support_filter_all(a);
	archive_read_support_format_tar(a);
	if (archive_read_open_filename(a, filename, 10240) != ARCHIVE_OK) {
		fprintf(stderr, "Cannot open FBA archive: %s\n", archive_error_string(a));
		goto done;
	}
	while ((r = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
		const char *raw = archive_entry_pathname(entry);
		const char *target = archive_entry_symlink(entry);
		char path[PATH_MAX];
		mode_t type = archive_entry_filetype(entry);
		la_int64_t size = archive_entry_size(entry);
		if (!normalize_relative(raw, path, sizeof(path))) {
			fprintf(stderr, "Unsafe archive path rejected\n");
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

static bool
parse_manifest_file(const char *filename, Manifest *manifest)
{
	int fd = -1;
	struct stat st;
	char *data = NULL;
	size_t offset = 0;
	bool ok = false;
	fd = open(filename, O_RDONLY | O_NOFOLLOW);
	if (fd == -1 || fstat(fd, &st) == -1 || !S_ISREG(st.st_mode) ||
	    st.st_size <= 0 || st.st_size > MAX_MANIFEST) {
		fprintf(stderr, "Cannot read installed manifest: %s\n", filename);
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

static bool
runtime_matches(const Manifest *m)
{
	struct utsname u;
	if (uname(&u) == -1)
		return false;
	if (strcmp(m->architecture, u.machine) != 0 ||
	    strcmp(m->runtime_release, u.release) != 0) {
		fprintf(stderr, "Bundle targets FreeBSD %s/%s; host is %s/%s\n",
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
	if (bundle != NULL && stat(bundle, &st) == 0)
		printf("Bundle image: %s (%lld bytes)\n", bundle, (long long)st.st_size);
	if (m->package_manifest[0] != '\0')
		printf("Runtime package list: %s\n", m->package_manifest);
}

static bool
ensure_directory(const char *path, mode_t mode)
{
	struct stat st;
	if (lstat(path, &st) == 0) {
		if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) || st.st_uid != 0) {
			fprintf(stderr, "Unsafe runtime directory: %s\n", path);
			return false;
		}
		return true;
	}
	if (errno != ENOENT || mkdir(path, mode) == -1) {
		perror(path);
		return false;
	}
	return true;
}

static bool
extract_archive(const char *filename, const char *root)
{
	struct archive *a = NULL, *disk = NULL;
	struct archive_entry *entry;
	int cwd = -1, r;
	bool ok = false;
	char path[PATH_MAX], buffer[65536];
	const int options = ARCHIVE_EXTRACT_OWNER | ARCHIVE_EXTRACT_PERM |
	    ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_SECURE_SYMLINKS |
	    ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_SECURE_NOABSOLUTEPATHS |
	    ARCHIVE_EXTRACT_SAFE_WRITES;

	cwd = open(".", O_RDONLY | O_DIRECTORY);
	if (cwd == -1 || chdir(root) == -1)
		goto done;
	a = archive_read_new();
	disk = archive_write_disk_new();
	if (a == NULL || disk == NULL)
		goto done;
	archive_read_support_filter_all(a);
	archive_read_support_format_tar(a);
	archive_write_disk_set_options(disk, options);
	archive_write_disk_set_standard_lookup(disk);
	if (archive_read_open_filename(a, filename, 10240) != ARCHIVE_OK)
		goto done;
	while ((r = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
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
		archive_entry_set_perm(entry, archive_entry_perm(entry) & ~022);
		r = archive_write_header(disk, entry);
		if (r < ARCHIVE_WARN)
			goto done;
		if (type == AE_IFREG) {
			la_ssize_t n;
			while ((n = archive_read_data(a, buffer, sizeof(buffer))) > 0) {
				if (archive_write_data(disk, buffer, (size_t)n) != n)
					goto done;
			}
			if (n < 0)
				goto done;
		} else if (archive_read_data_skip(a) != ARCHIVE_OK) {
			goto done;
		}
		if (archive_write_finish_entry(disk) < ARCHIVE_WARN)
			goto done;
	}
	if (r == ARCHIVE_EOF)
		ok = true;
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
	return ok;
}

static int
open_regular_beneath(const char *root, const char *relative, bool executable)
{
	char copy[PATH_MAX], *save = NULL, *part;
	int dirfd, fd = -1;
	struct stat st;
	if (!normalize_relative(relative, copy, sizeof(copy)) || strcmp(copy, ".") == 0)
		return -1;
	dirfd = open(root, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
	if (dirfd == -1)
		return -1;
	part = strtok_r(copy, "/", &save);
	while (part != NULL) {
		char *next = strtok_r(NULL, "/", &save);
		if (next == NULL) {
			fd = openat(dirfd, part, O_RDONLY | O_NOFOLLOW);
			break;
		}
		int nextfd = openat(dirfd, part, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
		close(dirfd);
		if (nextfd == -1)
			return -1;
		dirfd = nextfd;
		part = next;
	}
	close(dirfd);
	if (fd == -1 || fstat(fd, &st) == -1 || !S_ISREG(st.st_mode) ||
	    (executable && (st.st_mode & 0111) == 0)) {
		if (fd != -1)
			close(fd);
		return -1;
	}
	return fd;
}

static bool
validate_extracted(const char *root, const Manifest *m)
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

static int remove_entry(const char *, const struct stat *, int, struct FTW *);

static int
install_bundle(const char *filename)
{
	Manifest m;
	EntryList list = {0};
	char staging[PATH_MAX], root[PATH_MAX], final[PATH_MAX];
	char real_bundle[PATH_MAX];
	struct stat st;
	int rc = EX_SOFTWARE;

	if (geteuid() != 0) {
		fprintf(stderr, "Install requires root; use the system authorization tool\n");
		return EX_NOPERM;
	}
	if (realpath(filename, real_bundle) == NULL ||
	    !validate_archive(real_bundle, &m, &list) || !runtime_matches(&m))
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
	    mkdir(root, 0755) == -1 || !extract_archive(real_bundle, root) ||
	    !validate_extracted(root, &m)) {
		nftw(staging, remove_entry, 32, FTW_DEPTH | FTW_PHYS);
		goto done;
	}
	if (rename(staging, final) == -1) {
		perror("install app");
		nftw(staging, remove_entry, 32, FTW_DEPTH | FTW_PHYS);
		goto done;
	}
	printf("Installed %s %s\n", m.name, m.version);
	rc = 0;
done:
	entry_list_free(&list);
	return rc;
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
	if (!valid_id(id) || snprintf(appdir, sizeof(appdir), "%s/%s", FBA_DB, id) >=
	    (int)sizeof(appdir) || lstat(appdir, &st) == -1 || !S_ISDIR(st.st_mode) ||
	    S_ISLNK(st.st_mode) || st.st_uid != 0) {
		fprintf(stderr, "App is not installed or its path is unsafe\n");
		return EX_NOINPUT;
	}
	char manifest_path[PATH_MAX];
	Manifest m;
	if (snprintf(manifest_path, sizeof(manifest_path), "%s/root/manifest.json", appdir) >=
	    (int)sizeof(manifest_path) || !parse_manifest_file(manifest_path, &m) ||
	    strcmp(m.id, id) != 0) {
		fprintf(stderr, "Installed app metadata is invalid; refusing removal\n");
		return EX_DATAERR;
	}
	if (nftw(appdir, remove_entry, 32, FTW_DEPTH | FTW_PHYS) == -1) {
		perror("remove installed app");
		return EX_IOERR;
	}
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
		char path[PATH_MAX];
		Manifest m;
		struct stat st;
		if (de->d_name[0] == '.' || !valid_id(de->d_name))
			continue;
		if (snprintf(path, sizeof(path), "%s/%s/root/manifest.json", FBA_DB,
		    de->d_name) >= (int)sizeof(path) || lstat(path, &st) == -1 ||
		    !S_ISREG(st.st_mode) || st.st_uid != 0 ||
		    !parse_manifest_file(path, &m) || strcmp(m.id, de->d_name) != 0)
			continue;
		printf("%-42s %-18s %s\n", m.id, m.version, m.name);
	}
	closedir(dir);
	return 0;
}

static bool
copy_file_atomic(const char *source, const char *destination)
{
	char temp[PATH_MAX] = "";
	int src = -1, dst = -1;
	char buffer[16384];
	bool ok = false;
	struct stat dst_st;
	if (lstat(destination, &dst_st) == 0 &&
	    (!S_ISREG(dst_st.st_mode) || S_ISLNK(dst_st.st_mode)))
		return false;
	src = open(source, O_RDONLY);
	if (src == -1)
		goto done;
	struct stat st;
	if (fstat(src, &st) == -1 || !S_ISREG(st.st_mode))
		goto done;
	if (snprintf(temp, sizeof(temp), "%s.fba-XXXXXX", destination) >= (int)sizeof(temp))
		goto done;
	dst = mkstemp(temp);
	if (dst == -1)
		goto done;
	if (fchmod(dst, 0444) == -1)
		goto done;
	ssize_t n;
	while ((n = read(src, buffer, sizeof(buffer))) > 0) {
		ssize_t off = 0;
		while (off < n) {
			ssize_t w = write(dst, buffer + off, (size_t)(n - off));
			if (w <= 0)
				goto done;
			off += w;
		}
	}
	if (n < 0 || fsync(dst) == -1 || rename(temp, destination) == -1)
		goto done;
	ok = true;
done:
	if (src != -1)
		close(src);
	if (dst != -1)
		close(dst);
	if (!ok && temp[0] != '\0')
		unlink(temp);
	return ok;
}

static bool
read_default_network(char *interface, size_t ifcap, char *gateway,
    size_t gwcap, char *dns, size_t dnscap)
{
	char output[4096];
	char *save, *line;
	bool have_if = false, have_gw = false, have_dns = false;
	char *argv[] = { "/sbin/route", "-n", "get", "default", NULL };
	int status;
	if (!capture_command(argv[0], argv, output, sizeof(output), &status) || status != 0)
		return false;
	save = NULL;
	line = strtok_r(output, "\n", &save);
	while (line != NULL) {
		char value[256];
		if (sscanf(line, " gateway: %255s", value) == 1) {
			strlcpy(gateway, value, gwcap);
			have_gw = true;
		}
		if (sscanf(line, " interface: %255s", value) == 1) {
			strlcpy(interface, value, ifcap);
			have_if = true;
		}
		line = strtok_r(NULL, "\n", &save);
	}
	FILE *f = fopen("/etc/resolv.conf", "r");
	if (f == NULL)
		return false;
	while (fgets(output, sizeof(output), f) != NULL) {
		char value[256];
		if (sscanf(output, " nameserver %255s", value) == 1) {
			struct in_addr addr;
			if (inet_pton(AF_INET, value, &addr) == 1) {
				strlcpy(dns, value, dnscap);
				have_dns = true;
				break;
			}
		}
	}
	fclose(f);
	struct in_addr parsed_gateway, parsed_dns;
	return have_if && have_gw && have_dns && valid_interface(interface) &&
	    inet_pton(AF_INET, gateway, &parsed_gateway) == 1 &&
	    inet_pton(AF_INET, dns, &parsed_dns) == 1;
}

static bool
valid_interface(const char *s)
{
	if (*s == '\0' || strlen(s) >= 32)
		return false;
	for (; *s; s++)
		if (!( (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
		    (*s >= '0' && *s <= '9') || *s == '_' || *s == '-' || *s == '.'))
			return false;
	return true;
}

static bool
capture_command(const char *path, char *const argv[], char *out, size_t cap, int *status)
{
	int pipefd[2];
	pid_t pid;
	size_t used = 0;
	if (pipe(pipefd) == -1)
		return false;
	pid = fork();
	if (pid == -1) {
		close(pipefd[0]); close(pipefd[1]);
		return false;
	}
	if (pid == 0) {
		dup2(pipefd[1], STDOUT_FILENO);
		close(pipefd[0]); close(pipefd[1]);
		execv(path, argv);
		_exit(127);
	}
	close(pipefd[1]);
	while (used + 1 < cap) {
		ssize_t n = read(pipefd[0], out + used, cap - used - 1);
		if (n <= 0)
			break;
		used += (size_t)n;
	}
	close(pipefd[0]);
	out[used] = '\0';
	int wstatus;
	while (waitpid(pid, &wstatus, 0) == -1) {
		if (errno != EINTR)
			return false;
	}
	*status = WIFEXITED(wstatus) ? WEXITSTATUS(wstatus) : 128 + WTERMSIG(wstatus);
	return true;
}

static int
run_command(const char *path, char *const argv[], char *const envp[])
{
	pid_t pid = fork();
	int wstatus;
	if (pid == -1) {
		perror(path);
		return -1;
	}
	if (pid == 0) {
		if (envp != NULL)
			execve(path, argv, envp);
		else
			execv(path, argv);
		perror(path);
		_exit(127);
	}
	do {
		if (waitpid(pid, &wstatus, 0) != -1)
			break;
	} while (errno == EINTR);
	if (WIFEXITED(wstatus))
		return WEXITSTATUS(wstatus);
	if (WIFSIGNALED(wstatus))
		return 128 + WTERMSIG(wstatus);
	return -1;
}

static bool
pf_status(bool *enabled)
{
	char output[4096];
	char *argv[] = { "/sbin/pfctl", "-si", NULL };
	int status;
	if (access("/dev/pf", F_OK) == -1)
		return false;
	if (!capture_command(argv[0], argv, output, sizeof(output), &status) || status != 0)
		return false;
	*enabled = strstr(output, "Status: Enabled") != NULL;
	return strstr(output, "Status:") != NULL;
}

static bool
pf_rules_empty(void)
{
	char output[8192];
	char *argv[] = { "/sbin/pfctl", "-sr", NULL };
	int status;
	if (!capture_command(argv[0], argv, output, sizeof(output), &status) || status != 0)
		return false;
	for (char *p = output; *p; p++)
		if (!isspace((unsigned char)*p))
			return false;
	return true;
}

static bool
set_forwarding(int value, int *old_value)
{
	size_t len = sizeof(*old_value);
	int new_value = value;
	if (sysctlbyname("net.inet.ip.forwarding", old_value, &len, NULL, 0) == -1)
		return false;
	return sysctlbyname("net.inet.ip.forwarding", NULL, NULL, &new_value,
	    sizeof(new_value)) == 0;
}

static bool
create_pf_file(char *path, size_t cap, const char *ext_if, const char *jail_if,
	const char *dns)
{
	int fd;
	FILE *f;
	if (snprintf(path, cap, "/var/run/fba-pf.XXXXXX") >= (int)cap)
		return false;
	fd = mkstemp(path);
	if (fd == -1)
		return false;
	if (fchmod(fd, 0600) == -1 || (f = fdopen(fd, "w")) == NULL) {
		close(fd);
		unlink(path);
		return false;
	}
	fprintf(f,
	    "ext_if = \"%s\"\n"
	    "jail_if = \"%s\"\n"
	    "jail_ip = \"10.253.0.2\"\n"
	    "dns_server = \"%s\"\n"
	    "table <nonpublic> const { 0.0.0.0/8, 10.0.0.0/8, 100.64.0.0/10, "
	    "127.0.0.0/8, 169.254.0.0/16, 172.16.0.0/12, 192.0.0.0/24, "
	    "192.0.2.0/24, 192.168.0.0/16, 198.18.0.0/15, 198.51.100.0/24, "
	    "203.0.113.0/24, 224.0.0.0/4, 240.0.0.0/4 }\n"
	    "set block-policy drop\n"
	    "set skip on lo0\n"
	    "nat on $ext_if from $jail_ip to any -> ($ext_if)\n"
	    "pass in quick on $jail_if inet proto udp from $jail_ip to $dns_server port 53 keep state\n"
	    "pass in quick on $jail_if inet proto tcp from $jail_ip to $dns_server port 53 keep state\n"
	    "pass in quick on $jail_if inet proto tcp from $jail_ip to !<nonpublic> port 443 keep state\n"
	    "block in quick on $jail_if inet from $jail_ip to any\n"
	    "block out quick on $jail_if inet from any to $jail_ip\n"
	    "block in quick on $jail_if inet6 all\n"
	    "block out quick on $jail_if inet6 all\n",
	    ext_if, jail_if, dns);
	if (fclose(f) == -1) {
		unlink(path);
		return false;
	}
	return true;
}

static bool
safe_mkdirs(const char *path)
{
	char copy[PATH_MAX];
	char *p;
	strlcpy(copy, path, sizeof(copy));
	for (p = copy + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		if (mkdir(copy, 0755) == -1 && errno != EEXIST)
			return false;
		struct stat st;
		if (lstat(copy, &st) == -1 || !S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) ||
		    st.st_uid != 0 || (st.st_mode & 022) != 0)
			return false;
		*p = '/';
	}
	if (mkdir(copy, 0755) == -1 && errno != EEXIST)
		return false;
	struct stat st;
	return lstat(copy, &st) == 0 && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode) &&
	    st.st_uid == 0 && (st.st_mode & 022) == 0;
}

static bool
prepare_host_config(const char *root)
{
	char path[PATH_MAX], tmpdir[PATH_MAX];
	static const char *const files[] = { "hosts", "resolv.conf" };
	if (snprintf(path, sizeof(path), "%s/etc", root) >= (int)sizeof(path) ||
	    !safe_mkdirs(path))
		return false;
	struct stat etc_st;
	if (lstat(path, &etc_st) == -1 || etc_st.st_uid != 0 || (etc_st.st_mode & 022) != 0)
		return false;
	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		char dest[PATH_MAX];
		if (snprintf(dest, sizeof(dest), "%s/etc/%s", root, files[i]) >= (int)sizeof(dest) ||
		    strlen(dest) + sizeof(".fba-XXXXXX") >= PATH_MAX)
			return false;
		struct stat st;
		if (lstat(dest, &st) == 0 && (!S_ISREG(st.st_mode) || S_ISLNK(st.st_mode)))
			return false;
		if (!copy_file_atomic(strcmp(files[i], "hosts") == 0 ?
		    "/etc/hosts" : "/etc/resolv.conf", dest))
			return false;
	}
	if (snprintf(tmpdir, sizeof(tmpdir), "%s/.fba-host-sbin", root) >= (int)sizeof(tmpdir))
		return false;
	struct stat st;
	if (lstat(tmpdir, &st) == 0) {
		if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode))
			return false;
	} else if (errno != ENOENT || mkdir(tmpdir, 0555) == -1) {
		return false;
	}
	return true;
}

static int
run_app(const char *id, const char *username)
{
	char appdir[PATH_MAX], root[PATH_MAX], manifest_path[PATH_MAX];
	char jailname[128], ext_if[32] = "", host_if[32] = "", guest_if[32] = "";
	char dns[64] = "", pf_file[PATH_MAX] = "";
	char mountpoint[PATH_MAX];
	Manifest m;
	struct stat st;
	struct passwd *pw;
	bool network_pf = false, forwarding_changed = false, pf_rules_loaded = false;
	bool jail_created = false, mounted = false;
	int old_forwarding = -1, exit_code = EX_SOFTWARE;
	int lockfd = -1;
	char output[1024];
	int status;

	if (geteuid() != 0) {
		fprintf(stderr, "Run requires root; use the system authorization tool\n");
		return EX_NOPERM;
	}
	if (!valid_id(id) || (pw = getpwnam(username)) == NULL || pw->pw_uid == 0) {
		fprintf(stderr, "Choose an existing unprivileged user account\n");
		return EX_USAGE;
	}
	if (snprintf(appdir, sizeof(appdir), "%s/%s", FBA_DB, id) >= (int)sizeof(appdir) ||
	    snprintf(root, sizeof(root), "%s/root", appdir) >= (int)sizeof(root) ||
	    snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.json", root) >=
	    (int)sizeof(manifest_path) || lstat(root, &st) == -1 || !S_ISDIR(st.st_mode) ||
	    S_ISLNK(st.st_mode) || st.st_uid != 0 || !parse_manifest_file(manifest_path, &m) ||
	    strcmp(id, m.id) != 0 || !runtime_matches(&m) ||
	    !validate_extracted(root, &m)) {
		fprintf(stderr, "App is not installed or its image is invalid\n");
		return EX_NOINPUT;
	}
	if (snprintf(jailname, sizeof(jailname), "fba_%s", id + strlen("org.r-freebsd.")) >=
	    (int)sizeof(jailname))
		return EX_USAGE;
	for (char *p = jailname; *p; p++)
		if (*p == '.' || *p == '-')
			*p = '_';
	char *jls_argv[] = { "/usr/sbin/jls", "-j", jailname, NULL };
		if (!capture_command(jls_argv[0], jls_argv, output, sizeof(output), &status)) {
			fprintf(stderr, "Could not check existing jail state\n");
			return EX_UNAVAILABLE;
		}
		if (status == 0) {
		fprintf(stderr, "A jail with this app's name is already active\n");
		return EX_UNAVAILABLE;
	}
	if (m.network) {
		bool enabled;
		char rules[8192];
		char *rules_argv[] = { "/sbin/pfctl", "-sr", NULL };
		if (!pf_status(&enabled) || enabled || !pf_rules_empty()) {
			fprintf(stderr, "Network FBA launch requires PF to be disabled and unused\n");
			return EX_UNAVAILABLE;
		}
		if (!read_default_network(ext_if, sizeof(ext_if), (char[64]){0}, 64,
		    dns, sizeof(dns))) {
			fprintf(stderr, "Could not determine the host IPv4 route and DNS resolver\n");
			return EX_UNAVAILABLE;
		}
		if (!valid_interface(ext_if)) {
			fprintf(stderr, "Could not determine the host IPv4 interface\n");
			return EX_UNAVAILABLE;
		}
		if (!capture_command(rules_argv[0], rules_argv, rules, sizeof(rules), &status) ||
		    status != 0 || rules[0] != '\0') {
			fprintf(stderr, "Refusing to replace an existing PF ruleset\n");
			return EX_UNAVAILABLE;
		}
		lockfd = open("/var/run/fba-network.lock", O_CREAT | O_RDWR, 0600);
		if (lockfd == -1 || flock(lockfd, LOCK_EX | LOCK_NB) == -1) {
			fprintf(stderr, "Another network-enabled FBA is running\n");
			goto cleanup;
		}
		char *ifconfig_create[] = { "/sbin/ifconfig", "epair", "create", NULL };
		if (!capture_command(ifconfig_create[0], ifconfig_create, output, sizeof(output), &status) ||
		    status != 0 || sscanf(output, "%31s", host_if) != 1 ||
		    strncmp(host_if, "epair", 5) != 0 || host_if[strlen(host_if) - 1] != 'a') {
			fprintf(stderr, "Could not create an isolated network interface pair\n");
			goto cleanup;
		}
		strlcpy(guest_if, host_if, sizeof(guest_if));
		guest_if[strlen(guest_if) - 1] = 'b';
		char *ifconfig_addr[] = { "/sbin/ifconfig", host_if, "inet", "10.253.0.1/30", "up", NULL };
		if (run_command(ifconfig_addr[0], ifconfig_addr, NULL) != 0 ||
		    !create_pf_file(pf_file, sizeof(pf_file), ext_if, host_if, dns))
			goto cleanup;
		if (access("/dev/pf", F_OK) == -1) {
			char *load[] = { "/sbin/kldload", "pf", NULL };
			if (run_command(load[0], load, NULL) != 0)
				goto cleanup;
		}
		char *check_pf[] = { "/sbin/pfctl", "-n", "-f", pf_file, NULL };
		char *load_pf[] = { "/sbin/pfctl", "-f", pf_file, NULL };
		char *enable_pf[] = { "/sbin/pfctl", "-e", NULL };
		if (run_command(check_pf[0], check_pf, NULL) != 0)
			goto cleanup;
		if (!set_forwarding(1, &old_forwarding))
			goto cleanup;
		forwarding_changed = true;
		if (run_command(load_pf[0], load_pf, NULL) != 0)
			goto cleanup;
		pf_rules_loaded = true;
		if (run_command(enable_pf[0], enable_pf, NULL) != 0)
			goto cleanup;
		network_pf = true;
		if (!prepare_host_config(root))
			goto cleanup;
		if (snprintf(mountpoint, sizeof(mountpoint), "%s/.fba-host-sbin", root) >=
		    (int)sizeof(mountpoint))
			goto cleanup;
		char *mount_argv[] = { "/sbin/mount", "-t", "nullfs", "-o", "ro",
		    "/sbin", mountpoint, NULL };
		if (run_command(mount_argv[0], mount_argv, NULL) != 0)
			goto cleanup;
		mounted = true;
	} else {
		if (!ensure_directory("/var/db/fba", 0755) || !ensure_directory(FBA_DB, 0755))
			goto cleanup;
	}
	char name_arg[160], path_arg[PATH_MAX], host_arg[160], vnet_arg[64];
	snprintf(name_arg, sizeof(name_arg), "name=%s", jailname);
	snprintf(path_arg, sizeof(path_arg), "path=%s", root);
	snprintf(host_arg, sizeof(host_arg), "host.hostname=%s", jailname);
	if (m.network) {
		snprintf(vnet_arg, sizeof(vnet_arg), "vnet.interface=%s", guest_if);
		char *jail_argv[] = { "/usr/sbin/jail", "-c", name_arg, path_arg,
		    host_arg, "persist", "vnet", vnet_arg, "enforce_statfs=2", NULL };
		if (run_command(jail_argv[0], jail_argv, NULL) != 0)
			goto cleanup;
	} else {
		char *jail_argv[] = { "/usr/sbin/jail", "-c", name_arg, path_arg,
		    host_arg, "persist", "vnet", "enforce_statfs=2", NULL };
		if (run_command(jail_argv[0], jail_argv, NULL) != 0)
			goto cleanup;
	}
	jail_created = true;
	if (m.network) {
		char ifconfig_path[] = "/.fba-host-sbin/ifconfig";
		char route_path[] = "/.fba-host-sbin/route";
		char *lo_argv[] = { "/usr/sbin/jexec", jailname, ifconfig_path, "lo0", "up", NULL };
		char *if_argv[] = { "/usr/sbin/jexec", jailname, ifconfig_path, guest_if,
		    "inet", "10.253.0.2/30", "up", NULL };
		char *route_argv[] = { "/usr/sbin/jexec", jailname, route_path, "add", "default",
		    "10.253.0.1", NULL };
		if (run_command(lo_argv[0], lo_argv, NULL) != 0 ||
		    run_command(if_argv[0], if_argv, NULL) != 0 ||
		    run_command(route_argv[0], route_argv, NULL) != 0)
			goto cleanup;
	} else {
		fprintf(stderr, "Network disabled for %s\n", m.id);
	}
	char user_arg[128];
	if (snprintf(user_arg, sizeof(user_arg), "-u%s", pw->pw_name) >= (int)sizeof(user_arg))
		goto cleanup;
	const char *term = getenv("TERM");
	char term_env[128] = "TERM=dumb";
	if (term != NULL && safe_text(term) && strlen(term) < sizeof(term_env) - 5)
		snprintf(term_env, sizeof(term_env), "TERM=%s", term);
	char user_env[160], logname_env[160];
	snprintf(user_env, sizeof(user_env), "USER=%s", pw->pw_name);
	snprintf(logname_env, sizeof(logname_env), "LOGNAME=%s", pw->pw_name);
	char *envp[] = { "PATH=/usr/local/bin:/usr/bin:/bin", "HOME=/", "LANG=C",
	    term_env, user_env, logname_env, NULL };
	char *jexec_argv[] = { "/usr/sbin/jexec", user_arg, jailname, m.command, NULL };
	struct sigaction sa = { .sa_handler = on_signal };
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	exit_code = run_command(jexec_argv[0], jexec_argv, envp);
	if (interrupted && exit_code == 0)
		exit_code = 128 + SIGINT;
cleanup:
	if (jail_created) {
		char *jail_rm[] = { "/usr/sbin/jail", "-r", jailname, NULL };
		run_command(jail_rm[0], jail_rm, NULL);
	}
	if (mounted) {
		char *umount_argv[] = { "/sbin/umount", mountpoint, NULL };
		run_command(umount_argv[0], umount_argv, NULL);
	}
	if (host_if[0] != '\0' && strncmp(host_if, "epair", 5) == 0) {
		char *destroy[] = { "/sbin/ifconfig", host_if, "destroy", NULL };
		run_command(destroy[0], destroy, NULL);
	}
	if (pf_rules_loaded) {
		char *flush[] = { "/sbin/pfctl", "-F", "all", NULL };
		run_command(flush[0], flush, NULL);
	}
	if (network_pf) {
		char *disable[] = { "/sbin/pfctl", "-d", NULL };
		run_command(disable[0], disable, NULL);
	}
	if (forwarding_changed && old_forwarding >= 0) {
		if (sysctlbyname("net.inet.ip.forwarding", NULL, NULL, &old_forwarding,
		    sizeof(old_forwarding)) == -1)
			fprintf(stderr, "Could not restore IPv4 forwarding: %s\n", strerror(errno));
	}
	if (pf_file[0] != '\0')
		unlink(pf_file);
	if (lockfd != -1) {
		flock(lockfd, LOCK_UN);
		close(lockfd);
	}
	return exit_code < 0 ? EX_SOFTWARE : exit_code;
}

int
main(int argc, char **argv)
{
	if (argc == 3 && strcmp(argv[1], "info") == 0) {
		Manifest m;
		EntryList list = {0};
		char real_bundle[PATH_MAX];
		if (realpath(argv[2], real_bundle) == NULL ||
		    !validate_archive(real_bundle, &m, &list)) {
			entry_list_free(&list);
			return EX_DATAERR;
		}
		print_info(&m, real_bundle);
		entry_list_free(&list);
		return 0;
	}
	if (argc == 3 && strcmp(argv[1], "install") == 0)
		return install_bundle(argv[2]);
	if (argc == 2 && strcmp(argv[1], "list") == 0)
		return list_apps();
	if (argc == 5 && strcmp(argv[1], "run") == 0 && strcmp(argv[2], "--user") == 0)
		return run_app(argv[4], argv[3]);
	if (argc == 3 && strcmp(argv[1], "uninstall") == 0)
		return uninstall_app(argv[2]);
	usage();
	return EX_USAGE;
}
