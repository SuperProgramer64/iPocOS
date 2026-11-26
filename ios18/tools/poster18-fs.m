#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>

static atomic_uint reports;

static void issue(const char *operation, NSString *path, NSError *error)
{
    if (atomic_fetch_add_explicit(&reports, 1, memory_order_relaxed) >= 64)
        return;
    NSError *cause = error.userInfo[NSUnderlyingErrorKey];
    NSArray<NSString *> *parts = path.pathComponents;
    NSString *root = parts.count > 5 ?
        [NSString pathWithComponents:[parts subarrayWithRange:NSMakeRange(0,5)]] : path;
    char message[420];
    snprintf(message, sizeof(message), "POSTER18 %s path-prefix=%s error=%s/%ld cause=%s/%ld",
        operation, root.UTF8String ?: "", error.domain.UTF8String ?: "", (long)error.code,
        cause.domain.UTF8String ?: "", (long)cause.code);
    sysctlbyname("kern.hakios.say", NULL, NULL, message, strlen(message));
}

static void watch_path_operations(void)
{
    Class cls = [NSFileManager class];
    SEL make = @selector(createDirectoryAtPath:withIntermediateDirectories:attributes:error:);
    Method make_method = class_getInstanceMethod(cls, make);
    if (make_method) {
        BOOL (*original)(id, SEL, NSString *, BOOL, NSDictionary *, NSError **) =
            (void *)method_getImplementation(make_method);
        IMP replacement = imp_implementationWithBlock(^BOOL(
            id self, NSString *path, BOOL parents, NSDictionary *attrs, NSError **result) {
            NSError *__autoreleasing error = nil;
            BOOL ok = original(self, make, path, parents, attrs, result ?: &error);
            if (!ok)
                issue("mkdir", path, result ? *result : error);
            return ok;
        });
        method_setImplementation(make_method, replacement);
    }
    for (NSString *selector in @[@"moveItemAtURL:toURL:error:", @"copyItemAtURL:toURL:error:"]) {
        SEL method_sel = NSSelectorFromString(selector);
        Method method = class_getInstanceMethod(cls, method_sel);
        if (!method)
            continue;
        BOOL (*original)(id, SEL, NSURL *, NSURL *, NSError **) =
            (void *)method_getImplementation(method);
        IMP replacement = imp_implementationWithBlock(^BOOL(
            id self, NSURL *source, NSURL *destination, NSError **result) {
            NSError *__autoreleasing error = nil;
            BOOL ok = original(self, method_sel, source, destination, result ?: &error);
            if (!ok)
                issue(selector.UTF8String, destination.path, result ? *result : error);
            return ok;
        });
        method_setImplementation(method, replacement);
    }
}

__attribute__((constructor)) static void poster_trace(void)
{
    if (strcmp(getprogname(), "PosterBoard"))
        return;
    @autoreleasepool {
        const char message[] = "POSTER18 filesystem diagnostics active";
        sysctlbyname("kern.hakios.say", NULL, NULL, (void *)message, sizeof(message) - 1);
        watch_path_operations();
    }
}
