#define main fba_program_main
#include "../src/fba.c"
#undef main
#include <assert.h>

static void
replace_selection(const char *path, const void *data, size_t size)
{
	assert(unlink(path) == 0 || errno == ENOENT);
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
	assert(fd != -1);
	assert(write(fd, data, size) == (ssize_t)size);
	assert(close(fd) == 0);
}

int main(void)
{
	assert(geteuid() == 0);
	char directory[] = "/tmp/fba-selection-XXXXXX";
	assert(mkdtemp(directory) != NULL);
	char path[PATH_MAX], target[PATH_MAX], current[32], previous[32];
	assert(snprintf(path, sizeof(path), "%s/selection", directory) < (int)sizeof(path));
	assert(snprintf(target, sizeof(target), "%s/target", directory) < (int)sizeof(target));
	assert(read_selection(directory, current, previous));
	assert(strcmp(current, "root") == 0 && previous[0] == '\0');
	const char valid[] = "revision-aB09zZ\nroot\n";
	replace_selection(path, valid, sizeof(valid) - 1);
	assert(read_selection(directory, current, previous));
	assert(strcmp(current, "revision-aB09zZ") == 0 && strcmp(previous, "root") == 0);
	int fd = open(path, O_RDONLY | O_NOFOLLOW);
	assert(fd != -1);
	assert(fchmod(fd, 0620) == 0);
	assert(!read_selection(directory, current, previous));
	assert(fchmod(fd, 0600) == 0);
	struct passwd *other = getpwnam("nobody");
	assert(other != NULL && other->pw_uid != 0);
	assert(fchown(fd, other->pw_uid, (gid_t)-1) == 0);
	assert(!read_selection(directory, current, previous));
	assert(fchown(fd, 0, (gid_t)-1) == 0);
	assert(close(fd) == 0);
	const char *invalid[] = { "", "root\n", "root root\n", "root root extra\n",
	    "revision-../abc root\n", "revision-abc/12 root\n", "revision-abc123/.. root\n" };
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
		replace_selection(path, invalid[i], strlen(invalid[i]));
		assert(!read_selection(directory, current, previous));
	}
	const char nul[] = "revision-aB09zZ\nroot\0hidden";
	replace_selection(path, nul, sizeof(nul) - 1);
	assert(!read_selection(directory, current, previous));
	char oversized[128]; memset(oversized, 'a', sizeof(oversized));
	replace_selection(path, oversized, sizeof(oversized));
	assert(!read_selection(directory, current, previous));
	assert(unlink(path) == 0);
	assert(mkfifo(path, 0600) == 0);
	assert(!read_selection(directory, current, previous));
	assert(unlink(path) == 0);
	replace_selection(target, valid, sizeof(valid) - 1);
	assert(symlink("target", path) == 0);
	assert(!read_selection(directory, current, previous));
	assert(unlink(path) == 0 && unlink(target) == 0);

	char root[PATH_MAX];
	assert(snprintf(target, sizeof(target), "%s/root", directory) < (int)sizeof(target));
	assert(symlink("/etc", target) == 0);
	Manifest manifest;
	assert(!installed_root(directory, root, &manifest));
	assert(unlink(target) == 0 && mkdir(target, 0755) == 0);
	assert(snprintf(path, sizeof(path), "%s/root/manifest.json", directory) < (int)sizeof(path));
	assert(symlink("/etc/passwd", path) == 0);
	assert(!installed_root(directory, root, &manifest));
	assert(unlink(path) == 0 && rmdir(target) == 0 && rmdir(directory) == 0);
	puts("selection ownership, bounds and traversal checks passed");
	return 0;
}
