/* Ordinary-user FUSE view of files explicitly granted by the desktop chooser. */
#define FUSE_USE_VERSION 31
#include <fuse3/fuse.h>
#include <sys/acl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_TEMP 32
#define MAX_GRANTS 128
#define DOCUMENT_LIMIT (64 * 1024 * 1024)
#define ID_LENGTH 32
#define DIRECTORY (O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)

static int records;
static struct {
	char id[ID_LENGTH + 1];
	char name[NAME_MAX + 1];
	char actual[64];
	int directory;
} temps[MAX_TEMP];

typedef struct {
	char id[ID_LENGTH + 1];
	char name[NAME_MAX + 1];
	char approved[NAME_MAX + 1];
	int parent;
} File;

static bool
valid_id(const char *id)
{
	return strlen(id) == ID_LENGTH && strspn(id, "0123456789abcdef") == ID_LENGTH;
}

/* Walk the recorded canonical parent without following any path component. */
static int
open_parent(char *path)
{
	int directory = open("/", DIRECTORY);
	char *rest = path + 1;
	while (directory != -1 && *rest) {
		char *part = strsep(&rest, "/");
		if (!part[0] || !strcmp(part, ".") || !strcmp(part, "..") || strlen(part) > NAME_MAX) {
			close(directory);
			errno = EINVAL;
			return -1;
		}
		int next = openat(directory, part, DIRECTORY);
		int error = errno;
		close(directory);
		directory = next;
		errno = error;
		if (rest == NULL)
			break;
	}
	return directory;
}

static int
resolve(const char *path, File *file)
{
	char parent[PATH_MAX];
	uintmax_t device, inode;
	struct stat st;
	const char *name = strchr(path + 1, '/');
	size_t length = name ? (size_t)(name - path - 1) : strlen(path + 1);
	if (length != ID_LENGTH || (name && (strchr(name + 1, '/') || !name[1] ||
	    !strcmp(name + 1, ".") || !strcmp(name + 1, "..") || strlen(name + 1) > NAME_MAX)))
		return -ENOENT;
	memcpy(file->id, path + 1, ID_LENGTH);
	file->id[ID_LENGTH] = '\0';
	if (!valid_id(file->id))
		return -ENOENT;
	strlcpy(file->name, name ? name + 1 : "", sizeof(file->name));
	int fd = openat(records, file->id, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
	if (fd == -1)
		return -ENOENT;
	FILE *record = fdopen(fd, "r");
	if (record == NULL) {
		close(fd);
		return -EIO;
	}
	bool valid = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == getuid() &&
	    (st.st_mode & 077) == 0 && fscanf(record, "%ju %ju\n", &device, &inode) == 2 &&
	    fgets(parent, sizeof(parent), record) != NULL && parent[0] == '/' &&
	    strchr(parent, '\n') != NULL;
	fclose(record);
	if (!valid)
		return -ENOENT;
	*strchr(parent, '\n') = '\0';
	char *basename = strrchr(parent, '/');
	if (!basename || !basename[1] || !strcmp(basename + 1, ".") || !strcmp(basename + 1, "..") ||
	    strlcpy(file->approved, basename + 1, sizeof(file->approved)) >= sizeof(file->approved))
		return -ENOENT;
	*basename = '\0';
	file->parent = *parent ? open_parent(parent) : open("/", DIRECTORY);
	if (file->parent == -1) {
		int error = errno;
		return error ? -error : -EIO;
	}
	if (fstat(file->parent, &st) == 0 && st.st_dev == device && st.st_ino == inode &&
	    st.st_uid == getuid() && (st.st_mode & 022) == 0)
		return 0;
	close(file->parent);
	return -ESTALE;
}

static int
temp_index(const File *file)
{
	for (int i = 0; i < MAX_TEMP; i++)
		if (temps[i].actual[0] && !strcmp(temps[i].id, file->id) &&
		    !strcmp(temps[i].name, file->name))
			return i;
	return -1;
}

static bool
safe_file(const struct stat *st)
{
	return S_ISREG(st->st_mode) && st->st_uid == getuid() && st->st_nlink == 1;
}

static bool
mode_only(int fd)
{
	const acl_type_t types[] = { ACL_TYPE_ACCESS, ACL_TYPE_NFS4 };
	for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
		acl_t acl = acl_get_fd_np(fd, types[i]);
		if (acl == NULL) {
			if (errno != EINVAL && errno != EOPNOTSUPP)
				return false;
			continue;
		}
		int trivial = 0;
		bool safe = acl_is_trivial_np(acl, &trivial) == 0 && trivial;
		acl_free(acl);
		if (!safe)
			return false;
	}
	return true;
}

static int
attributes(const char *path, struct stat *st, struct fuse_file_info *info)
{
	(void)info;
	memset(st, 0, sizeof(*st));
	st->st_mode = S_IFDIR | 0700;
	st->st_nlink = 2;
	st->st_uid = getuid();
	st->st_gid = getgid();
	if (!strcmp(path, "/"))
		return 0;
	File file;
	int result = resolve(path, &file);
	if (result)
		return result;
	if (file.name[0]) {
		int index = temp_index(&file);
		const char *name = index < 0 ? file.approved : temps[index].actual;
		if (index < 0 && strcmp(file.name, file.approved))
			result = -ENOENT;
		else if (fstatat(file.parent, name, st, AT_SYMLINK_NOFOLLOW) == -1)
			result = -errno;
		else if (!safe_file(st))
			result = -EACCES;
		else
			st->st_mode &= ~07000;
	}
	close(file.parent);
	return result;
}

static int
list(const char *path, void *buf, fuse_fill_dir_t fill, off_t off, struct fuse_file_info *info,
    enum fuse_readdir_flags flags)
{
	(void)off; (void)info; (void)flags;
	fill(buf, ".", NULL, 0, 0);
	fill(buf, "..", NULL, 0, 0);
	if (!strcmp(path, "/")) {
		int fd = openat(records, ".", DIRECTORY);
		if (fd == -1)
			return -errno;
		DIR *directory = fdopendir(fd);
		if (directory == NULL) {
			close(fd);
			return -errno;
		}
		struct dirent *entry;
		int count = 0;
		while ((entry = readdir(directory)) != NULL && count < MAX_GRANTS)
			if (valid_id(entry->d_name)) {
				fill(buf, entry->d_name, NULL, 0, 0);
				count++;
			}
		closedir(directory);
		return 0;
	}
	File file;
	int result = resolve(path, &file);
	if (result)
		return result;
	struct stat st;
	if (fstatat(file.parent, file.approved, &st, AT_SYMLINK_NOFOLLOW) == 0 && safe_file(&st))
		fill(buf, file.approved, NULL, 0, 0);
	for (int i = 0; i < MAX_TEMP; i++)
		if (temps[i].actual[0] && !strcmp(temps[i].id, file.id))
			fill(buf, temps[i].name, NULL, 0, 0);
	close(file.parent);
	return 0;
}

static int
open_document(const char *path, struct fuse_file_info *info, bool create)
{
	File file;
	int result = resolve(path, &file);
	if (result)
		return result;
	int index = temp_index(&file), fd = -1;
	int flags = (info->flags & (O_ACCMODE | O_APPEND)) | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
	if (!strcmp(file.name, file.approved)) {
		if (create)
			flags |= O_CREAT | O_EXCL;
		fd = openat(file.parent, file.approved, flags, 0600);
	} else if (index >= 0) {
		if (create)
			errno = EEXIST;
		else
			fd = openat(file.parent, temps[index].actual, flags);
	} else if (create && file.name[0]) {
		errno = ENOSPC;
		for (int i = 0; i < MAX_TEMP; i++) {
			if (temps[i].actual[0])
				continue;
			snprintf(temps[i].actual, sizeof(temps[i].actual), ".fba-write-%016jx",
			    (uintmax_t)(((uint64_t)arc4random() << 32) | arc4random()));
			fd = openat(file.parent, temps[i].actual, flags | O_CREAT | O_EXCL, 0600);
			if (fd != -1) {
				temps[i].directory = file.parent;
				strlcpy(temps[i].id, file.id, sizeof(temps[i].id));
				strlcpy(temps[i].name, file.name, sizeof(temps[i].name));
				file.parent = -1;
			} else {
				temps[i].actual[0] = '\0';
			}
			break;
		}
	} else {
		errno = ENOENT;
	}
	result = fd == -1 ? -errno : 0;
	if (file.parent != -1)
		close(file.parent);
	if (result)
		return result;
	struct stat st;
	if (fstat(fd, &st) != 0 || !safe_file(&st) || !mode_only(fd))
		result = -EACCES;
	else if ((info->flags & O_TRUNC) && ftruncate(fd, 0) == -1)
		result = -errno;
	if (result)
		close(fd);
	else
		info->fh = (uint64_t)fd;
	return result;
}

static int open_file(const char *path, struct fuse_file_info *info) { return open_document(path, info, false); }
static int create_file(const char *path, mode_t mode, struct fuse_file_info *info) { (void)mode; return open_document(path, info, true); }
static int read_file(const char *path, char *buf, size_t size, off_t off, struct fuse_file_info *info) {
	(void)path;
	ssize_t result = pread((int)info->fh, buf, size, off);
	return result < 0 ? -errno : (int)result;
}
static int write_file(const char *path, const char *buf, size_t size, off_t off, struct fuse_file_info *info) {
	(void)path;
	if (off < 0 || off > DOCUMENT_LIMIT || size > (size_t)(DOCUMENT_LIMIT - off))
		return -EFBIG;
	ssize_t result = pwrite((int)info->fh, buf, size, off);
	return result < 0 ? -errno : (int)result;
}
static int
attribute_fd(const char *path, struct fuse_file_info *info)
{
	if (info == NULL) {
		struct fuse_file_info writable = { .flags = O_WRONLY };
		int result = open_document(path, &writable, false);
		return result ? result : (int)writable.fh;
	}
	int fd = (int)info->fh;
	struct stat st;
	int flags = fcntl(fd, F_GETFL);
	if (flags == -1 || (flags & O_ACCMODE) == O_RDONLY ||
	    fstat(fd, &st) == -1 || !safe_file(&st) || !(st.st_mode & S_IWUSR) || !mode_only(fd))
		return -EACCES;
	return fd;
}

static int
truncate_file(const char *path, off_t size, struct fuse_file_info *info)
{
	if (size < 0)
		return -EINVAL;
	if (size > DOCUMENT_LIMIT)
		return -EFBIG;
	int fd = attribute_fd(path, info);
	if (fd < 0)
		return fd;
	int result = ftruncate(fd, size) == 0 ? 0 : -errno;
	if (info == NULL)
		close(fd);
	return result;
}

/* FreeBSD FUSE can send cached timestamps along with a size change. */
static int
set_file_times(const char *path, const struct timespec times[2], struct fuse_file_info *info)
{
	int fd = attribute_fd(path, info);
	if (fd < 0)
		return fd;
	int result = futimens(fd, times) == 0 ? 0 : -errno;
	if (info == NULL)
		close(fd);
	return result;
}

static int release_file(const char *path, struct fuse_file_info *info) {
	(void)path;
	return close((int)info->fh) == 0 ? 0 : -errno;
}
static int sync_file(const char *path, int data, struct fuse_file_info *info) {
	(void)path; (void)data;
	return fsync((int)info->fh) == 0 ? 0 : -errno;
}

static int
remove_temp(const char *path)
{
	File file;
	int result = resolve(path, &file);
	if (result)
		return result;
	close(file.parent);
	int index = temp_index(&file);
	if (index < 0)
		return -EPERM;
	if (unlinkat(temps[index].directory, temps[index].actual, 0) == -1 && errno != ENOENT)
		return -errno;
	close(temps[index].directory);
	temps[index].actual[0] = '\0';
	return 0;
}

static int
publish(const char *from, const char *to, unsigned int flags)
{
	File source, target;
	int result = resolve(from, &source);
	if (result)
		return result;
	close(source.parent);
	int index = temp_index(&source);
	if (index < 0 || flags)
		return -EPERM;
	result = resolve(to, &target);
	if (result)
		return result;
	struct stat st;
	if (strcmp(source.id, target.id) || strcmp(target.name, target.approved)) {
		result = -EPERM;
	} else if (fstatat(target.parent, target.approved, &st, AT_SYMLINK_NOFOLLOW) == 0) {
		int original = openat(target.parent, target.approved,
		    O_RDWR | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		int replacement = openat(temps[index].directory, temps[index].actual,
		    O_RDWR | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		struct stat current, pending, latest;
		if (original == -1 || replacement == -1 || fstat(original, &current) == -1 ||
		    !safe_file(&current) || current.st_dev != st.st_dev || current.st_ino != st.st_ino ||
		    !(current.st_mode & S_IWUSR) || !mode_only(original) ||
		    fstat(replacement, &pending) == -1 || !safe_file(&pending) || !mode_only(replacement)) {
			result = -EACCES;
		} else if ((pending.st_gid != current.st_gid &&
		    fchown(replacement, current.st_uid, current.st_gid) == -1) ||
		    fchmod(replacement, current.st_mode & 0777) == -1 || fsync(replacement) == -1) {
			result = -errno;
		} else if (fstatat(target.parent, target.approved, &latest, AT_SYMLINK_NOFOLLOW) == -1 ||
		    !safe_file(&latest) || latest.st_dev != current.st_dev || latest.st_ino != current.st_ino ||
		    latest.st_gid != current.st_gid || latest.st_mode != current.st_mode || !mode_only(original)) {
			result = -EACCES;
		} else if (renameat(temps[index].directory, temps[index].actual, target.parent, target.approved) == -1) {
			result = -errno;
		}
		if (original != -1)
			close(original);
		if (replacement != -1)
			close(replacement);
	} else if (errno != ENOENT || linkat(temps[index].directory, temps[index].actual,
	    target.parent, target.approved, 0) == -1) {
		result = -errno;
	} else if (unlinkat(temps[index].directory, temps[index].actual, 0) == -1) {
		result = -errno;
	}
	if (!result) {
		close(temps[index].directory);
		temps[index].actual[0] = '\0';
		if (fsync(target.parent) == -1)
			result = -errno;
	}
	close(target.parent);
	return result;
}

static const struct fuse_operations operations = {
	.getattr = attributes, .readdir = list, .open = open_file, .create = create_file,
	.read = read_file, .write = write_file, .release = release_file, .fsync = sync_file,
	.unlink = remove_temp, .rename = publish, .truncate = truncate_file, .utimens = set_file_times,
};

int
main(int argc, char **argv)
{
	if (argc != 3 || geteuid() == 0)
		return EXIT_FAILURE;
	records = open(argv[1], DIRECTORY);
	if (records == -1)
		return EXIT_FAILURE;
	char *args[] = { argv[0], "-f", "-s", "-o", "fsname=fba-documents,noexec,default_permissions",
	    argv[2], NULL };
	int result = fuse_main(6, args, &operations, NULL);
	for (int i = 0; i < MAX_TEMP; i++)
		if (temps[i].actual[0]) {
			unlinkat(temps[i].directory, temps[i].actual, 0);
			close(temps[i].directory);
		}
	close(records);
	return result;
}
