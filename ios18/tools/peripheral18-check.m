#import <AudioToolbox/AudioToolbox.h>
#import <CoreHaptics/CoreHaptics.h>
#import <CoreMotion/CoreMotion.h>
#import <Foundation/Foundation.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/socket.h>

static BOOL wifi_has_address(void)
{
    struct ifaddrs *interfaces = NULL;
    if (getifaddrs(&interfaces) != 0)
        return NO;
    BOOL has_address = NO;
    for (const struct ifaddrs *item = interfaces; item; item = item->ifa_next) {
        if (item->ifa_addr && item->ifa_addr->sa_family == AF_INET &&
            (item->ifa_flags & IFF_UP) && strcmp(item->ifa_name, "en0") == 0) {
            has_address = YES;
            break;
        }
    }
    freeifaddrs(interfaces);
    return has_address;
}

static int check_network(void)
{
    BOOL ipv4 = wifi_has_address();
    printf("en0_ipv4=%d\n", ipv4);
    if (!ipv4)
        return 2;
    NSURLSessionConfiguration *config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
    config.allowsCellularAccess = NO;
    config.timeoutIntervalForRequest = 5;
    config.timeoutIntervalForResource = 8;
    NSURLSession *session = [NSURLSession sessionWithConfiguration:config];
    dispatch_semaphore_t finished = dispatch_semaphore_create(0);
    __block NSInteger status = 0;
    NSURLSessionDataTask *task = [session dataTaskWithURL:[NSURL URLWithString:@"https://www.apple.com/library/test/success.html"]
          completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        if ([response isKindOfClass:NSHTTPURLResponse.class])
            status = [(NSHTTPURLResponse *)response statusCode];
        printf("https_status=%ld response_bytes=%lu error=%ld\n",
            (long)status, (unsigned long)data.length, (long)error.code);
        dispatch_semaphore_signal(finished);
    }];
    [task resume];
    long wait = dispatch_semaphore_wait(finished, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC));
    [session invalidateAndCancel];
    return !wait && status == 200 ? 0 : 1;
}

static int check_haptics(void)
{
    BOOL supported = CHHapticEngine.capabilitiesForHardware.supportsHaptics;
    printf("corehaptics_supported=%d\n", supported);
    dispatch_semaphore_t finished = dispatch_semaphore_create(0);
    AudioServicesPlaySystemSoundWithCompletion(kSystemSoundID_Vibrate, ^{
        dispatch_semaphore_signal(finished);
    });
    long wait = dispatch_semaphore_wait(finished, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC));
    printf("vibrate_api_completed=%d\n", wait == 0);
    return wait == 0 ? 0 : 1;
}

static int check_motion(void)
{
    CMMotionManager *manager = [[CMMotionManager alloc] init];
    printf("accelerometer_available=%d gyro_available=%d\n",
        manager.accelerometerAvailable, manager.gyroAvailable);
    if (!manager.accelerometerAvailable || !manager.gyroAvailable)
        return 1;
    manager.accelerometerUpdateInterval = 0.05;
    manager.gyroUpdateInterval = 0.05;
    [manager startAccelerometerUpdates];
    [manager startGyroUpdates];
    NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:3];
    do {
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    } while ((!manager.accelerometerData || !manager.gyroData) && deadline.timeIntervalSinceNow > 0);
    BOOL acceleration = manager.accelerometerData != nil;
    BOOL rotation = manager.gyroData != nil;
    [manager stopAccelerometerUpdates];
    [manager stopGyroUpdates];
    printf("accelerometer_sample=%d gyro_sample=%d\n", acceleration, rotation);
    return acceleration && rotation ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    @autoreleasepool {
        if (strcmp(argv[1], "network") == 0)
            return check_network();
        if (strcmp(argv[1], "haptics") == 0)
            return check_haptics();
        if (strcmp(argv[1], "motion") == 0)
            return check_motion();
    }
    return 2;
}
