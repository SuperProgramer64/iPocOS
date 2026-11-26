/* Use Apple's own preference switches for controller-specific scan offload. */
#import <Foundation/Foundation.h>
#import <CoreFoundation/CoreFoundation.h>
#include <unistd.h>

int main(void)
{
    if (setgid(501) || setuid(501))
        return 1;
    @autoreleasepool {
        CFStringRef domain = CFSTR("com.apple.MobileBluetooth.debug");
        NSDictionary *changes = @{
            @"ScanEnhancements": @{@"DisableScanEnhancements": @YES},
            @"LowPowerCoreScan": @{@"DisableLowPowerCoreScan": @YES}
        };
        for (NSString *group in changes) {
            CFPropertyListRef old = CFPreferencesCopyAppValue((__bridge CFStringRef)group, domain);
            NSMutableDictionary *value = old && CFGetTypeID(old) == CFDictionaryGetTypeID()
                ? [(__bridge NSDictionary *)old mutableCopy] : [NSMutableDictionary dictionary];
            [value addEntriesFromDictionary:changes[group]];
            CFPreferencesSetAppValue((__bridge CFStringRef)group, (__bridge CFDictionaryRef)value, domain);
            if (old) CFRelease(old);
        }
        if (!CFPreferencesAppSynchronize(domain))
            return 2;
        for (NSString *group in changes) {
            CFPropertyListRef value = CFPreferencesCopyAppValue((__bridge CFStringRef)group, domain);
            BOOL matches = value && [(__bridge NSDictionary *)value isEqualToDictionary:changes[group]];
            if (value) CFRelease(value);
            if (!matches)
                return 3;
        }
        puts("Native Bluetooth host scan switches persisted and read back");
    }
    return 0;
}
