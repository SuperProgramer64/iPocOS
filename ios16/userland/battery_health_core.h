#ifndef HAKIOS_BATTERY_HEALTH_CORE_H
#define HAKIOS_BATTERY_HEALTH_CORE_H
#include <stdint.h>

static inline int hakios_battery_health_percent(int full_uah, int design_uah)
{
	if (full_uah <= 0 || design_uah <= 0 || full_uah > 15000000 || design_uah > 15000000)
		return -1;
	int64_t percent = ((int64_t)full_uah * 100 + design_uah / 2) / design_uah;
	return percent > 100 ? 100 : (int)percent;
}
#endif
