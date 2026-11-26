#import <Foundation/Foundation.h>
#import <LocalAuthentication/LocalAuthentication.h>

#include <stdio.h>
#include <sys/sysctl.h>

static NSString *
biometry_name(LABiometryType type)
{
    switch (type) {
    case LABiometryTypeNone:
        return @"none";
    case LABiometryTypeTouchID:
        return @"touch_id";
    case LABiometryTypeFaceID:
        return @"face_id";
    default:
        return @"other";
    }
}

static id
read_integer(const char *name)
{
    int value;
    size_t length = sizeof(value);
    if (sysctlbyname(name, &value, &length, NULL, 0) != 0 || length != sizeof(value)) {
        return [NSNull null];
    }
    return @(value);
}

static id
read_text(const char *name)
{
    char value[512];
    size_t length = sizeof(value);
    if (sysctlbyname(name, value, &length, NULL, 0) != 0 ||
        length == 0 || length > sizeof(value) || value[length - 1] != '\0') {
        return [NSNull null];
    }
    NSString *text = [NSString stringWithUTF8String:value];
    return text ?: [NSNull null];
}

BOOL
TouchIDEnrollmentPending(LABiometryType type, NSError *error)
{
    return type == LABiometryTypeTouchID &&
        [error.domain isEqualToString:LAErrorDomain] &&
        error.code == LAErrorBiometryNotEnrolled;
}

NSDictionary *
TouchIDReadinessReport(void)
{
    LAContext *context = [[LAContext alloc] init];
    NSError *failure = nil;
    BOOL available = [context canEvaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics
                                          error:&failure];
    LABiometryType type = context.biometryType;
    [context invalidate];

    return @{
        @"biometry": biometry_name(type),
        @"biometric_policy_available": @(available),
        @"touch_id_detected": @((BOOL)(type == LABiometryTypeTouchID)),
        @"touch_id_enrollment_pending": @(TouchIDEnrollmentPending(type, failure)),
        @"touch_id_ready": @((BOOL)(available && type == LABiometryTypeTouchID)),
        @"error_domain": failure.domain ?: [NSNull null],
        @"error_code": failure ? @(failure.code) : [NSNull null],
        @"mitee_endpoint": read_integer("kern.hakios.mitee_dst"),
        @"fpc_irq": read_integer("kern.hakios.fpc_irq"),
        @"illumination": read_text("kern.hakios.udfps_state"),
    };
}

#ifndef TOUCHID_READINESS_APP
int
main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc != 1) {
            fprintf(stderr, "usage: %s\n", argv[0]);
            return 2;
        }

        NSData *json = [NSJSONSerialization dataWithJSONObject:TouchIDReadinessReport()
                                                       options:NSJSONWritingSortedKeys error:NULL];
        if (!json || fwrite(json.bytes, 1, json.length, stdout) != json.length || putchar('\n') == EOF) {
            fprintf(stderr, "could not write Touch ID readiness report\n");
            return 1;
        }
        return 0;
    }
}
#endif
