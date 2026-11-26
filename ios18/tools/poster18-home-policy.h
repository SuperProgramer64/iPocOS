#ifndef HAKIOS_POSTER18_HOME_POLICY_H
#define HAKIOS_POSTER18_HOME_POLICY_H

#import <Foundation/Foundation.h>

static inline BOOL useLivePairedPoster(BOOL idleSnapshot, BOOL paired, id descriptor)
{
    if (!idleSnapshot || !paired || ![descriptor isKindOfClass:NSString.class])
        return NO;
    return [@[@"7595", @"7600", @"7605", @"7610", @"7615"] containsObject:descriptor];
}

#endif
