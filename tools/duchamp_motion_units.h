#ifndef DUCHAMP_MOTION_UNITS_H
#define DUCHAMP_MOTION_UNITS_H
#include <stdbool.h>
#include <stdint.h>

static inline bool duchamp_motion_ticks(int64_t ns, int64_t anchor_ns,
    uint64_t anchor_ticks, uint32_t numer, uint32_t denom, uint64_t *ticks)
{
	if (ns <= 0 || anchor_ns <= 0 || !numer || !denom) return false;
	bool forward = ns >= anchor_ns;
	uint64_t delta = forward ? (uint64_t)(ns - anchor_ns) : (uint64_t)(anchor_ns - ns);
	uint64_t quotient = delta / numer;
	if (quotient > UINT64_MAX / denom) return false;
	uint64_t whole = quotient * denom;
	uint64_t part = delta % numer * denom / numer;
	if (whole > UINT64_MAX - part) return false;
	uint64_t converted = whole + part;
	if (forward) {
		if (anchor_ticks > UINT64_MAX - converted) return false;
		*ticks = anchor_ticks + converted;
	} else {
		if (converted > anchor_ticks) return false;
		*ticks = anchor_ticks - converted;
	}
	return true;
}

/* Native sensorhub gain converts counts into Android's SI sensor units. */
static inline bool duchamp_motion_axes(unsigned type, const int32_t raw[3],
    uint32_t gain, double axes[3])
{
	if (!gain || (type != 1 && type != 4)) return false;
	double scale = 1.0 / gain;
	/* iOS acceleration uses g with the opposite gravity sign. */
	if (type == 1) scale /= -9.80665;
	for (unsigned i = 0; i < 3; i++) axes[i] = raw[i] * scale;
	return true;
}
#endif
