#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
    if (setgid(501) || setuid(501)) { perror("mobile audio test"); return 1; }
    @autoreleasepool {
        AVAudioSession *session = [AVAudioSession sharedInstance];
        NSError *error = nil;
        if (![session setCategory:AVAudioSessionCategoryPlayback error:&error] ||
            ![session setActive:YES error:&error]) {
            printf("audio18: session error domain=%s code=%ld\n",
                   error.domain.UTF8String, (long)error.code);
            return 1;
        }
        NSArray<AVAudioSessionPortDescription *> *outputs = session.currentRoute.outputs;
        printf("audio18: outputs=%lu rate=%.0f channels=%lu\n",
               (unsigned long)outputs.count, session.sampleRate,
               (unsigned long)session.outputNumberOfChannels);
        for (AVAudioSessionPortDescription *port in outputs)
            printf("audio18: type=%s\n", port.portType.UTF8String);
        [session setActive:NO error:nil];
        return outputs.count ? 0 : 2;
    }
}
