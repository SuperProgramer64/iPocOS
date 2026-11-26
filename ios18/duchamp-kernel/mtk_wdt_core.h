/*
 * MT6897's TOPRGU watchdog (/soc/watchdog@1c00a000), the part with no hardware in it. Pure C, run on the Mac by tests/test_mtk_wdt.py,
 * used by the loader (arming it) and by the kernel's hakios.mtkwdt.c (feeding it). Register layout as Linux's
 * drivers/watchdog/mtk_wdt.c has it (read, not copied). The reboot mode at +0x24 survives the reset it makes: a hung kernel
 * comes back as the recovery the loader marked there.
 */
#ifndef MTK_WDT_CORE_H
#define MTK_WDT_CORE_H

#include <stdint.h>

#define MTK_WDT_BASE         0x1c00a000ULL
#define MTK_WDT_MODE         0x00u
#define MTK_WDT_LENGTH       0x04u
#define MTK_WDT_RESTART      0x08u
#define MTK_WDT_MODE_KEY     0x22000000u
#define MTK_WDT_RESTART_KEY  0x1971u
#define MTK_WDT_MODE_EN      (1u << 0)
#define MTK_WDT_MODE_IRQ     (1u << 3)
#define MTK_WDT_MODE_DUAL    (1u << 6)
#define MTK_WDT_MAX_S        31u
#define MTK_WDT_MIN_S        2u

/* A unit is 512 ticks of the 32 kHz clock: 64 a second, from bit 5; the key is 8 */
static inline uint32_t
mtk_wdt_length(uint32_t seconds)
{
	if (seconds > MTK_WDT_MAX_S) {
		seconds = MTK_WDT_MAX_S;
	}
	if (seconds < MTK_WDT_MIN_S) {
		seconds = MTK_WDT_MIN_S;
	}
	return (seconds << 6) << 5 | 0x8u;
}

/* On, and a reset when it expires: no interrupt in its place, no dual mode */
static inline uint32_t
mtk_wdt_mode_on(uint32_t mode)
{
	return ((mode & 0xffffffu) & ~(MTK_WDT_MODE_IRQ | MTK_WDT_MODE_DUAL)) | MTK_WDT_MODE_EN | MTK_WDT_MODE_KEY;
}

static inline uint32_t
mtk_wdt_mode_off(uint32_t mode)
{
	return ((mode & 0xffffffu) & ~MTK_WDT_MODE_EN) | MTK_WDT_MODE_KEY;
}

#endif /* MTK_WDT_CORE_H */
