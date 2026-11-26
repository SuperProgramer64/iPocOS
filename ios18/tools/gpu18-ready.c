/* Wait for the native Panthor service before launchd starts backboardd. */
#include <stdbool.h>
#include <stdio.h>
#include <time.h>

#ifndef HOST_TEST
#include <IOKit/IOKitLib.h>

static bool gpu_ready(void)
{
    io_service_t service = IOServiceGetMatchingService(
        MACH_PORT_NULL, IOServiceMatching("HakiosCSF"));
    if (service == IO_OBJECT_NULL)
        return false;
    IOObjectRelease(service);
    return true;
}

static double monotonic_seconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec + now.tv_nsec / 1e9;
}

static void pause_poll(void)
{
    const struct timespec interval = { .tv_sec = 0, .tv_nsec = 250000000 };
    nanosleep(&interval, NULL);
}
#else
#include <assert.h>
static double now, ready_at;
static unsigned sleeps;
static bool gpu_ready(void) { return now >= ready_at; }
static double monotonic_seconds(void) { return now; }
static void pause_poll(void) { now += 0.25; sleeps++; }
#endif

static bool wait_for_gpu(double timeout)
{
    const double deadline = monotonic_seconds() + timeout;
    do {
        if (gpu_ready())
            return true;
        if (monotonic_seconds() >= deadline)
            return false;
        pause_poll();
    } while (true);
}

int main(void)
{
#ifdef HOST_TEST
    ready_at = 0;
    assert(wait_for_gpu(90) && sleeps == 0);
    ready_at = 31.5;
    assert(wait_for_gpu(90) && now == 31.5 && sleeps == 126);
    now = 0;
    ready_at = 91;
    assert(!wait_for_gpu(90) && now == 90);
    return 0;
#else
    const double start = monotonic_seconds();
    const bool ready = wait_for_gpu(90);
    fprintf(stderr, "GPU18: HakiosCSF %s after %.2f s\n",
        ready ? "ready" : "unavailable, continuing boot", monotonic_seconds() - start);
    return ready ? 0 : 1;
#endif
}
