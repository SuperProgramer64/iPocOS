#import <Foundation/Foundation.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
    alarm(12);
    @autoreleasepool {
        if (!dlopen("/System/Library/PrivateFrameworks/PlugInKit.framework/PlugInKit", RTLD_LAZY))
            return 1;
        id host = ((id (*)(id,SEL))objc_msgSend)(NSClassFromString(@"PKHost"), sel_registerName("defaultHost"));
        SEL discover = sel_registerName("discoverPlugInsForAttributes:flags:found:");
        if (![host respondsToSelector:discover])
            return 1;
        NSDictionary *query = @{@"NSExtensionPointName":@"com.apple.posterkit.provider"};
        __block BOOL done = NO;
        __block NSArray *matches;
        __block NSError *error;
        void (^reply)(NSArray *, NSError *) = ^(NSArray *results, NSError *failure) {
            matches = results;
            error = failure;
            done = YES;
        };
        ((void (*)(id,SEL,id,unsigned long long,id))objc_msgSend)(host, discover, query,
            1024 | 8 | 16, reply);
        NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:8];
        while (!done && deadline.timeIntervalSinceNow > 0)
            [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
        printf("PosterBoard providers: %lu, response=%d error=%s/%ld\n",
            (unsigned long)matches.count, done, error.domain.UTF8String ?: "", (long)error.code);
        return done && !error && matches.count ? 0 : 2;
    }
}
