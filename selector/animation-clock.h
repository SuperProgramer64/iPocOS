#ifndef IPOCOS_ANIMATION_CLOCK_H
#define IPOCOS_ANIMATION_CLOCK_H
#include <stdint.h>

/* Frames already past their deadlines need not be drawn before handoff. */
static inline uint64_t animation_deadline(uint64_t freq, unsigned duration_ms,
                                          unsigned frames, unsigned step)
{
    return (freq * duration_ms * step + frames * 1000u - 1u) / (frames * 1000u);
}

static inline unsigned animation_step(uint64_t elapsed, uint64_t freq, unsigned duration_ms,
                                      unsigned frames, unsigned minimum)
{
    uint64_t duration = freq * duration_ms;
    if (elapsed >= (duration + 999u) / 1000u)
        return frames;
    unsigned step = (elapsed * frames * 1000u) / duration;
    return step > minimum ? step : minimum;
}
#endif
