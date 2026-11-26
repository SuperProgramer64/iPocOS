/* End SMC enumeration on the Poco, which has no Apple SMC device. */
#include <IOKit/IOKitLib.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>

extern int SMCGetKeyFromIndex(void *, uint32_t, uint32_t *);
static int no_apple_smc;
static atomic_flag reported = ATOMIC_FLAG_INIT;
static void note(const char *message)
{
    sysctlbyname("kern.hakios.say", NULL, NULL, (void *)message, strlen(message));
}

__attribute__((constructor)) static void check_platform(void)
{
    if (strcmp(getprogname(), "PerfPowerServices"))
        return;
    char args[2048];
    size_t size = sizeof(args);
    if (sysctlbyname("kern.bootargs", args, &size, NULL, 0) ||
        !strstr(args, "hakios_native_ui=1") || !strstr(args, "mali=3"))
        return;
    io_service_t service = IOServiceGetMatchingService(MACH_PORT_NULL, IOServiceMatching("AppleSMC"));
    if (service != IO_OBJECT_NULL) {
        IOObjectRelease(service);
        return;
    }
    no_apple_smc = 1;
    note("POWERLOG18: no AppleSMC present");
}

static int key_from_index(void *connection, uint32_t index, uint32_t *key)
{
    if (no_apple_smc) {
        if (!atomic_flag_test_and_set_explicit(&reported, memory_order_relaxed))
            note("POWERLOG18: end of available SMC keys");
        return -4; /* libSMC end of enumeration */
    }
    return SMCGetKeyFromIndex(connection, index, key);
}

__attribute__((used,section("__DATA,__interpose")))
static const struct {
    const void *replacement;
    const void *original;
} smc_index = { (const void *)key_from_index, (const void *)SMCGetKeyFromIndex };
