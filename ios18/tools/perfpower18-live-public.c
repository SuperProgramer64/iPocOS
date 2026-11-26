#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

extern int proc_name(int, void *, uint32_t);

int main(int argc, char **argv)
{
    bool remove = argc == 3 && !strcmp(argv[2], "remove");
    if (argc != 2 && !remove)
        return 2;
    int pid = atoi(argv[1]);
    char name[256] = {0};
    if (pid <= 1 || proc_name(pid, name, sizeof(name)) <= 0 || strcmp(name, "PerfPowerServices")) {
        fputs("PerfPowerServices PID validation failed\n", stderr);
        return 2;
    }
    char config[4096], previous[4096];
    size_t length = sizeof(config);
    if (sysctlbyname("kern.exec_inject", config, &length, NULL, 0)) {
        perror("read injection configuration");
        return 1;
    }
    const char entry[] = ";/private/var/tmp/hakios-services/perfpower18-smc.dylib PerfPowerServices";
    size_t used = strnlen(config, sizeof(config));
    if (used == sizeof(config) || (!remove && sizeof(entry) > sizeof(config) - used))
        return 2;
    memcpy(previous, config, used + 1);
    char *found = strstr(config, entry);
    if (remove && found) {
        size_t remaining = strlen(found + sizeof(entry) - 1);
        memmove(found, found + sizeof(entry) - 1, remaining + 1);
    } else if (!remove && !found) {
        memcpy(config + used, entry, sizeof(entry));
    } else {
        return 0;
    }
    if (sysctlbyname("kern.exec_inject", NULL, NULL, config, strlen(config) + 1)) {
        perror("update injection configuration");
        return 1;
    }
    if (kill(pid, SIGTERM)) {
        sysctlbyname("kern.exec_inject", NULL, NULL, previous, used + 1);
        perror("restart PerfPowerServices");
        return 1;
    }
    puts("PerfPowerServices restart requested");
    return 0;
}
