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

int main(void)
{
    const int seconds = 10;
    int old_value;
    size_t old_length = sizeof(old_value);
    if (sysctlbyname("kern.hakios.fb_trace", &old_value, &old_length,
                     (void *)&seconds, sizeof(seconds))) {
        perror("frame trace start");
        return 1;
    }
    sleep(seconds + 1);
    size_t length = 65536 * sizeof(struct trace_record);
    struct trace_record *trace = malloc(length);
    if (!trace || sysctlbyname("kern.hakios.fb_trace_ring", trace, &length, NULL, 0)) {
        perror("frame trace read");
        return 1;
    }
    mach_timebase_info_data_t timebase;
    if (mach_timebase_info(&timebase) != KERN_SUCCESS || !timebase.denom)
        return 1;
    double ms_per_tick = (double)timebase.numer / timebase.denom / 1000000;
    uint64_t first = 0, previous = 0;
    unsigned shown = 0, ready = 0;
    double worst = 0;
    for (size_t i = 0; i < length / sizeof(*trace); ++i) {
        struct trace_record rec = trace[i];
        if (rec.kind == 3)
            ++ready;
        if (rec.kind != 4)
            continue;
        if (!first)
            first = rec.tick;
        if (previous && rec.tick > previous) {
            double gap = (rec.tick - previous) * ms_per_tick;
            if (gap > worst)
                worst = gap;
        }
        previous = rec.tick;
        ++shown;
    }
    printf("timebase=%u/%u window_s=%d swaps_gpu_done=%u swaps_presented=%u\n",
        timebase.numer, timebase.denom, seconds, ready, shown);
    if (shown > 1 && previous > first)
        printf("presentation_rate=%.2f interval_s=%.3f max_gap_ms=%.2f\n",
            (shown - 1) * 1000 / ((previous - first) * ms_per_tick),
            (previous - first) * ms_per_tick / 1000, worst);
    free(trace);
    return 0;
}
