/* Report the actual charge-limit capability in Settings on the Poco. */
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <sys/sysctl.h>

static BOOL noChargeLimit(id receiver, SEL action)
{
    (void)receiver;
    (void)action;
    return NO;
}

static void adaptBatteryBundle(const struct mach_header *image, intptr_t slide)
{
    static const uint8_t uuid[16] = {
        0xda, 0xc3, 0x3c, 0x59, 0x4d, 0xca, 0x34, 0x14,
        0xb1, 0x70, 0x94, 0x83, 0xd7, 0x5a, 0xce, 0x22
    };
    if (image->magic != MH_MAGIC_64 || image->filetype != MH_BUNDLE)
        return;

    const struct mach_header_64 *header = (const void *)image;
    const uint8_t *at = (const void *)(header + 1);
    const uint8_t *end = at + header->sizeofcmds;
    bool matches = false;
    for (uint32_t i = 0; i < header->ncmds && (size_t)(end - at) >= sizeof(struct load_command); ++i) {
        const struct load_command *command = (const void *)at;
        if (command->cmdsize < sizeof(*command) || command->cmdsize > (size_t)(end - at))
            return;
        if (command->cmd == LC_UUID && command->cmdsize == sizeof(struct uuid_command)) {
            matches = memcmp(((const struct uuid_command *)command)->uuid, uuid, sizeof(uuid)) == 0;
            break;
        }
        at += command->cmdsize;
    }
    if (!matches)
        return;

    Class cls = objc_lookUpClass("PLBatteryUIBackendModel");
    Method method = cls ? class_getInstanceMethod(cls,
        sel_registerName("supportsChargingFixedLimit")) : NULL;
    if (!method || strcmp(method_getTypeEncoding(method), "B16@0:8") ||
        (uintptr_t)ptrauth_strip((void *)method_getImplementation(method),
            ptrauth_key_function_pointer) != (uintptr_t)slide + 0xb998UL)
        return;

    method_setImplementation(method, (IMP)noChargeLimit);
    const char message[] = "BATTERY18 Settings reports the unimplemented charge-limit feature as unavailable";
    sysctlbyname("kern.hakios.say", NULL, NULL, (void *)message, sizeof(message) - 1);
}

__attribute__((constructor)) static void registerBatteryCapability(void)
{
    if (strcmp(getprogname(), "Preferences") != 0)
        return;
    int temperature;
    size_t size = sizeof(temperature);
    if (sysctlbyname("kern.hakios.battery_temperature_c", &temperature, &size, NULL, 0) != 0 ||
        size != sizeof(temperature))
        return;
    _dyld_register_func_for_add_image(adaptBatteryBundle);
}
