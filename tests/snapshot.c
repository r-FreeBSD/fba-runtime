#include <archive.h>
#include <errno.h>
#include <stdbool.h>

static bool fail_finalize;
static int
finish_image(struct archive *disk)
{
	int result = archive_write_close(disk);
	if (fail_finalize && result == ARCHIVE_OK) {
		archive_set_error(disk, EIO, "Injected image finalization error");
		return ARCHIVE_FATAL;
	}
	return result;
}

#define archive_write_close finish_image
#define main fba_cli_main
#include "../src/fba.c"
#undef main
#undef archive_write_close
#include <assert.h>

int
main(int argc, char **argv)
{
    assert(render_name("renderD128"));
    assert(render_name("renderD129"));
    assert(!render_name("card0"));
    assert(!render_name("renderD"));
    assert(!render_name("renderD128/../card0"));
    assert(!render_name("renderD-1"));
	assert(argc == 3);
	int fd = snapshot_bundle(argv[1]);
	assert(fd != -1);
	int source = open(argv[1], O_WRONLY | O_TRUNC);
	assert(source != -1);
	assert(write(source, "changed", 7) == 7);
	close(source);
	Manifest m;
	EntryList entries = {0};
	assert(validate_archive(fd, &m, &entries));
	entry_list_free(&entries);
	if (geteuid() == 0) {
		char complete[PATH_MAX], failed[PATH_MAX];
		assert(snprintf(complete, sizeof(complete), "%s/complete", argv[2]) < (int)sizeof(complete));
		assert(snprintf(failed, sizeof(failed), "%s/failed", argv[2]) < (int)sizeof(failed));
		assert(mkdir(complete, 0700) == 0 && mkdir(failed, 0700) == 0);
		assert(extract_archive(fd, complete));
		fail_finalize = true;
		assert(!extract_archive(fd, failed));
	}
	close(fd);
	return 0;
}
