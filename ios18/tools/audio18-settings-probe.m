/* Trigger one stock UI sound from an existing iOS application session. */
#import <AudioToolbox/AudioToolbox.h>
#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>
#include <notify.h>
#include <sys/sysctl.h>

static void note(NSString *message)
{
    const char *text = message.UTF8String;
    sysctlbyname("kern.hakios.say", NULL, NULL, (void *)text, strlen(text));
}

static void reportRoute(void)
{
    AVAudioSession *session = [AVAudioSession sharedInstance];
    NSMutableArray<NSString *> *types = [NSMutableArray array];
    for (AVAudioSessionPortDescription *port in session.currentRoute.outputs)
        [types addObject:port.portType];
    note([NSString stringWithFormat:@"AUDIO18 Settings route output=%@ rate=%.0f channels=%lu",
        [types componentsJoinedByString:@","], session.sampleRate,
        (unsigned long)session.outputNumberOfChannels]);
}

__attribute__((constructor)) static void activateProbe(void)
{
    if (strcmp(getprogname(), "Preferences") != 0)
        return;
    static int token;
    static SystemSoundID playing;
    uint32_t result = notify_register_dispatch("com.hakios.audio18.diagnostic", &token,
        dispatch_get_main_queue(), ^(int notification) {
            (void)notification;
            if (playing)
                return;
            NSURL *file = [NSURL fileURLWithPath:@"/System/Library/Audio/UISounds/Tock.caf"];
            SystemSoundID sound = 0;
            OSStatus status = AudioServicesCreateSystemSoundID((__bridge CFURLRef)file, &sound);
            if (status != noErr) {
                note([NSString stringWithFormat:@"AUDIO18 Settings could not create stock sound: %d", status]);
                return;
            }
            playing = sound;
            note(@"AUDIO18 Settings requested stock Tock sound");
            AudioServicesPlaySystemSoundWithCompletion(sound, ^{
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (playing != sound)
                        return;
                    note(@"AUDIO18 Settings received system sound completion");
                    reportRoute();
                    AudioServicesDisposeSystemSoundID(sound);
                    playing = 0;
                });
            });
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC),
                dispatch_get_main_queue(), ^{
                    if (playing != sound)
                        return;
                    note(@"AUDIO18 Settings system sound completion timed out");
                    reportRoute();
                    AudioServicesDisposeSystemSoundID(sound);
                    playing = 0;
                });
        });
    if (result == NOTIFY_STATUS_OK)
        note(@"AUDIO18 Settings on-demand system sound test ready");
}
