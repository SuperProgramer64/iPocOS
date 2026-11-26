#include <assert.h>
#include <stdbool.h>
#include <math.h>
#include <stdio.h>

#include "poster18-home-policy.h"

int main(void)
{
    assert(shouldRefreshPairedHome(true, 1.0, true, false));
    assert(!shouldRefreshPairedHome(true, 0.0, true, false));
    assert(!shouldRefreshPairedHome(true, 0.5, true, false));
    assert(!shouldRefreshPairedHome(false, 1.0, true, false));
    assert(!shouldRefreshPairedHome(true, 1.0, false, false));
    assert(!shouldRefreshPairedHome(true, 1.0, true, true));
    assert(!shouldRefreshPairedHome(true, NAN, true, false));
    puts("Paired wallpaper refresh only uses a valid snapshot after unlock");
    return 0;
}
