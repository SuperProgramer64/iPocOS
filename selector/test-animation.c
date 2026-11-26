#include <assert.h>
#include "animation-clock.h"

int main(void)
{
    const uint64_t freq = 26000000;
    assert(animation_step(0, freq, 640, 40, 0) == 0);
    assert(animation_step(freq * 32 / 1000, freq, 640, 40, 0) == 2);
    assert(animation_step(freq * 272 / 1000, freq, 640, 40, 2) == 17);
    assert(animation_step(freq * 15 / 1000, freq, 640, 40, 1) == 1);
    assert(animation_step(9 * freq, freq, 640, 40, 2) == 40);
    assert(animation_step(freq * 672 / 1000, freq, 1344, 84, 0) == 42);
    assert(animation_deadline(freq, 1344, 84, 84) == freq * 1344 / 1000);
    assert(animation_deadline(freq, 640, 40, 40) == freq * 640 / 1000);
}
