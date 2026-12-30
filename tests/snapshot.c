#define main fba_cli_main
#include "../src/fba.c"
#undef main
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
	assert(argc == 2);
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
	close(fd);
	return 0;
}
