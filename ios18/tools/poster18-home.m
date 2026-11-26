/* Keep the native Collections portal attached for the affected stock paired
 * wallpapers. The 22G100 idle path detaches it in favor of a snapshot that
 * renders as a flat gray on this compositor. */
#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <stdatomic.h>
#include <sys/sysctl.h>

#include "poster18-home-policy.h"

static void note(const char *message)
{
    sysctlbyname("kern.hakios.say", NULL, NULL, (void *)message, strlen(message));
}

static BOOL matchesMethod(Class cls, SEL selector, char result, unsigned int argc, char arg)
{
    Method method = class_getInstanceMethod(cls, selector);
    if (!method || method_getNumberOfArguments(method) != argc)
        return NO;
    char type[16];
    method_getReturnType(method, type, sizeof(type));
    if (type[0] != result)
        return NO;
    if (argc > 2) {
        method_getArgumentType(method, 2, type, sizeof(type));
        if (type[0] != arg)
            return NO;
    }
    return YES;
}

__attribute__((constructor)) static void configureHomePortal(void)
{
    if (strcmp(getprogname(), "SpringBoard") != 0)
        return;
    NSDictionary *system = [NSDictionary dictionaryWithContentsOfFile:
        @"/System/Library/CoreServices/SystemVersion.plist"];
    if (![system[@"ProductBuildVersion"] isEqualToString:@"22G100"])
        return;

    const char *framework = "/System/Library/PrivateFrameworks/PaperBoardUI.framework/PaperBoardUI";
    if (!dlopen(framework, RTLD_LAZY | RTLD_LOCAL))
        return;
    Class cls = objc_lookUpClass("PBUIPosterHomeViewController");
    SEL idle = sel_registerName("showsSnapshotWhenIdleForMode:");
    SEL paired = sel_registerName("reflectsLock");
    SEL descriptor = sel_registerName("_descriptorIdentity");
    if (!cls ||
        !matchesMethod(cls, idle, 'B', 3, 'q') ||
        !matchesMethod(cls, paired, 'B', 2, 0) ||
        !matchesMethod(cls, descriptor, '@', 2, 0))
        return;

    Method method = class_getInstanceMethod(cls, idle);
    BOOL (*original)(id, SEL, NSInteger) = (void *)method_getImplementation(method);
    IMP replacement = imp_implementationWithBlock(^BOOL(id controller, NSInteger mode) {
        BOOL idleSnapshot = original(controller, idle, mode);
        if (!idleSnapshot || mode != 1 || !((BOOL (*)(id, SEL))objc_msgSend)(controller, paired))
            return idleSnapshot;
        id selected = ((id (*)(id, SEL))objc_msgSend)(controller, descriptor);
        if (!useLivePairedPoster(idleSnapshot, YES, selected))
            return idleSnapshot;
        static atomic_bool reported;
        if (!atomic_exchange(&reported, true))
            note("POSTER18 using the original paired wallpaper portal");
        return NO;
    });
    method_setImplementation(method, replacement);
    note("POSTER18 paired Home portal policy active");
}
