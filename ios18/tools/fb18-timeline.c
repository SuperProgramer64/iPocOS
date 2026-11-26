#include <errno.h>
#include <mach/mach_time.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/sysctl.h>
#include <unistd.h>

struct trace_record {
    uint64_t tick;
    uint32_t kind, swap_id, a, b;
};

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    char *end = NULL;
    errno = 0;
    long seconds = strtol(argv[1], &end, 10);
    if (errno || !end || *end || seconds < 1 || seconds > 30)
        return 2;
    int duration = (int)seconds;
    int previous;
    size_t previous_size = sizeof(previous);
    if (sysctlbyname("kern.hakios.fb_trace", &previous, &previous_size,
                     &duration, sizeof(duration))) {
        perror("frame trace start");
        return 1;
    }
    puts("trace-ready");
    fflush(stdout);
    sleep(duration + 1);

    size_t capacity = 65536 * sizeof(struct trace_record);
    struct trace_record *trace = malloc(capacity);
    if (!trace)
        return 1;
    size_t length = capacity;
    mach_timebase_info_data_t timebase;
    if (sysctlbyname("kern.hakios.fb_trace_ring", trace, &length, NULL, 0) ||
        mach_timebase_info(&timebase) != KERN_SUCCESS || !timebase.denom) {
        free(trace);
        return 1;
    }

    printf("timebase %u %u\n", timebase.numer, timebase.denom);
    for (size_t i = 0; i < length / sizeof(*trace); ++i) {
        const struct trace_record *r = &trace[i];
        printf("%llu %u %u %u %u\n", r->tick, r->kind, r->swap_id, r->a, r->b);
    }
    free(trace);
    return 0;
}
