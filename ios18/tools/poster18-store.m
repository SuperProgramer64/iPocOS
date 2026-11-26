/*
 * Compatibility metadata for PosterBoard's generated store on the HFS+ iOS 18
 * Data volume. HFS+ on this port accepts the NSURL setter without persisting
 * the class, which breaks PosterBoard's read-after-write check during migration.
 * The separate xattr records the requested value for that check.
 *
 * Root cause reference: Bergamota tools/sweetnet/sweetfp.m.
 */
#import <Foundation/Foundation.h>
#import <TargetConditionals.h>
#include <sys/xattr.h>

static const char storeClassAttribute[] = "org.hakios.posterboard.requested-class";

static BOOL storePath(NSString *path)
{
    if ([path hasPrefix:@"/var/"])
        path = [@"/private" stringByAppendingString:path];
    NSString *mobile = @"/private/var/mobile/";
    if (![path hasPrefix:mobile])
        return NO;
    NSArray<NSString *> *parts = [[path substringFromIndex:mobile.length] pathComponents];
    if ([parts containsObject:@".."])
        return NO;

    NSUInteger library = NSNotFound;
    if ([parts.firstObject isEqualToString:@"Library"])
        library = 0;
    else if (parts.count > 5 && [parts[0] isEqualToString:@"Containers"] &&
             [parts[1] isEqualToString:@"Data"] && [parts[2] isEqualToString:@"Application"] &&
             [parts[4] isEqualToString:@"Library"])
        library = 4;
    if (library == NSNotFound)
        return NO;

    for (NSUInteger i = library + 1; i < parts.count; i++) {
        NSString *part = parts[i];
        if ([part isEqualToString:@"PosterBoard"] ||
            [part isEqualToString:@"PRBPosterExtensionDataStore"] ||
            [part hasPrefix:@"PRDataStore_"])
            return YES;
    }
    return NO;
}

static NSString *readStoreClass(NSURL *url)
{
    char bytes[128];
    ssize_t n = getxattr(url.fileSystemRepresentation, storeClassAttribute,
                        bytes, sizeof(bytes), 0, XATTR_NOFOLLOW);
    return n > 0 ? [[NSString alloc] initWithBytes:bytes length:(NSUInteger)n
                                         encoding:NSUTF8StringEncoding] : nil;
}

static BOOL writeStoreClass(NSURL *url, id value)
{
    if (![value isKindOfClass:NSString.class])
        return NO;
    const char *bytes = [(NSString *)value UTF8String];
    size_t n = strlen(bytes);
    return n > 0 && n <= 128 && setxattr(url.fileSystemRepresentation,
        storeClassAttribute, bytes, n, 0, XATTR_NOFOLLOW) == 0;
}

#if TARGET_OS_IOS
#import <objc/runtime.h>
#include <limits.h>
#include <stdatomic.h>
#include <sys/mount.h>
#include <sys/sysctl.h>

static BOOL isHFSStoreURL(NSURL *url)
{
    if (!url.isFileURL || !storePath(url.path))
        return NO;
    char resolved[PATH_MAX];
    struct statfs fs;
    if (!realpath(url.fileSystemRepresentation, resolved) ||
        !storePath([NSString stringWithUTF8String:resolved]) || statfs(resolved, &fs) != 0)
        return NO;
    return strcmp(fs.f_fstypename, "hfs") == 0;
}

static void reportStoreEvent(const char *event)
{
    sysctlbyname("kern.hakios.say", NULL, NULL, (void *)event, strlen(event));
}

static void rememberClass(NSURL *url, id value)
{
    if (!value || !isHFSStoreURL(url))
        return;
    static atomic_bool firstSuccess, firstFailure;
    BOOL ok = writeStoreClass(url, value);
    if (ok && !atomic_exchange(&firstSuccess, true))
        reportStoreEvent("POSTER18 store metadata persisted");
    if (!ok && !atomic_exchange(&firstFailure, true))
        reportStoreEvent("POSTER18 store metadata write failed");
}

static NSString *storedClass(NSURL *url)
{
    NSString *value = isHFSStoreURL(url) ? readStoreClass(url) : nil;
    static atomic_bool reported;
    if (value && !atomic_exchange(&reported, true))
        reportStoreEvent("POSTER18 store metadata read back");
    return value;
}

static void replaceURLMethod(SEL selector, id (^replace)(IMP))
{
    Method method = class_getInstanceMethod(NSURL.class, selector);
    if (method)
        method_setImplementation(method, imp_implementationWithBlock(
            replace(method_getImplementation(method))));
}

__attribute__((constructor)) static void configurePosterStore(void)
{
    if (strcmp(getprogname(), "PosterBoard") != 0)
        return;

    replaceURLMethod(@selector(setResourceValue:forKey:error:), ^id(IMP implementation) {
        BOOL (*original)(NSURL *, SEL, id, NSURLResourceKey, NSError **) = (void *)implementation;
        SEL selector = @selector(setResourceValue:forKey:error:);
        return ^BOOL(NSURL *url, id value, NSURLResourceKey key, NSError **error) {
            BOOL ok = original(url, selector, value, key, error);
            if (ok && [key isEqualToString:NSURLFileProtectionKey])
                rememberClass(url, value);
            return ok;
        };
    });
    replaceURLMethod(@selector(setResourceValues:error:), ^id(IMP implementation) {
        BOOL (*original)(NSURL *, SEL, NSDictionary *, NSError **) = (void *)implementation;
        SEL selector = @selector(setResourceValues:error:);
        return ^BOOL(NSURL *url, NSDictionary *values, NSError **error) {
            BOOL ok = original(url, selector, values, error);
            if (ok)
                rememberClass(url, values[NSURLFileProtectionKey]);
            return ok;
        };
    });
    replaceURLMethod(@selector(getResourceValue:forKey:error:), ^id(IMP implementation) {
        BOOL (*original)(NSURL *, SEL, id *, NSURLResourceKey, NSError **) = (void *)implementation;
        SEL selector = @selector(getResourceValue:forKey:error:);
        return ^BOOL(NSURL *url, id *value, NSURLResourceKey key, NSError **error) {
            BOOL ok = original(url, selector, value, key, error);
            if (ok && value && !*value && [key isEqualToString:NSURLFileProtectionKey])
                *value = storedClass(url);
            return ok;
        };
    });
    replaceURLMethod(@selector(resourceValuesForKeys:error:), ^id(IMP implementation) {
        NSDictionary *(*original)(NSURL *, SEL, NSArray *, NSError **) = (void *)implementation;
        SEL selector = @selector(resourceValuesForKeys:error:);
        return ^NSDictionary *(NSURL *url, NSArray *keys, NSError **error) {
            NSDictionary *values = original(url, selector, keys, error);
            if (!values || values[NSURLFileProtectionKey] ||
                ![keys containsObject:NSURLFileProtectionKey])
                return values;
            NSString *value = storedClass(url);
            if (!value)
                return values;
            NSMutableDictionary *completed = [values mutableCopy];
            completed[NSURLFileProtectionKey] = value;
            return completed;
        };
    });
    reportStoreEvent("POSTER18 HFS store compatibility active");
}
#endif
