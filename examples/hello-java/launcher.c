#include <sys/types.h>
#include <sys/sysctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(void)
{
    int jailed = 0;
    size_t size = sizeof(jailed);
    char uid[32];
    if (getuid() == 0 || sysctlbyname("security.jail.jailed", &jailed, &size, NULL, 0) || jailed != 1)
        return 1;
    snprintf(uid, sizeof(uid), "%u", (unsigned)getuid());
    if (setenv("FBA_SAMPLE_UID", uid, 1) || setenv("FBA_SAMPLE_JAILED", "1", 1)) return 1;
    execl("/usr/local/openjdk21/bin/java", "java", "-XX:-UsePerfData", "-XX:ActiveProcessorCount=2",
        "-Xms16m", "-Xmx64m", "-Djava.io.tmpdir=/.fba-state", "-cp", "/app", "Hello", (char *)NULL);
    perror("start bundled JVM");
    return 1;
}
