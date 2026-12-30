#include <sys/types.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(void)
{
    const char *mode = getenv("FBA_AUDIO"), *path = getenv("FBA_AUDIO_DEVICE");
    struct rlimit core;
    if (getuid() == 0 || getrlimit(RLIMIT_CORE, &core) || core.rlim_cur || !mode || !path)
        return 1;
    if (!strcmp(mode, "none")) {
        if (*path || open("/dev/dsp0", O_WRONLY | O_NONBLOCK) != -1) return 2;
        puts("audio=denied core=disabled");
        return 0;
    }
    if (strcmp(mode, "playback")) return 3;
    int fd = open(path, O_WRONLY | O_NONBLOCK);
    if (fd == -1) { perror("open playback"); return 4; }
    unsigned char silence[1600]; memset(silence, 0x80, sizeof(silence));
    if (write(fd, silence, sizeof(silence)) <= 0) return 5;
    close(fd);
    fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd != -1 || errno != EACCES) return 6;
    /* Ownership must forbid changing the host device to owner-only permissions. */
    if (chmod(path, 0600) != -1 || errno != EPERM) return 7;
    if (open("/dev/mixer0", O_RDWR) != -1 || open("/dev/sndstat", O_RDONLY) != -1) return 8;
    puts("playback=ok microphone=denied chmod=denied mixer=hidden core=disabled");
    return 0;
}
