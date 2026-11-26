/*
 * Debug output for bare-metal code on POCO X6 Pro (duchamp, MT6897):
 *
 *  - plog_*: the ramoops console zone (plog.h). Shows up in OrangeFox / Android as
 *    /sys/fs/pstore/console-ramoops-0.
 *  - fbcon_*: text and bars on the panel: 1220 x 2712 AMOLED, LK's framebuffer
 *    (/chosen/atag,videolfb: 0xfcc2f000, panel n11a_41_02_0b_dsc_vdo).
 *
 * Nothing here resets the phone. The loader does, and only with Android's kernel in the image (boot_choice.h).
 */
#ifndef MTKDBG_H
#define MTKDBG_H

#include <stdint.h>
#include <stddef.h>
#include "font8x16.h"
#include "plog.h"

#define TOPRGU_BASE          0x1c00a000ULL
#define TOPRGU_MODE          (TOPRGU_BASE + 0x00)
#define TOPRGU_LENGTH        (TOPRGU_BASE + 0x04)
#define TOPRGU_RESTART       (TOPRGU_BASE + 0x08)

#define TOPRGU_MODE_KEY      0x22000000u
#define TOPRGU_RESTART_KEY   0x1971u

/* LK's framebuffer (mblock-15-framebuffer): 1220x2712 AMOLED
 * Hardware overlay (disp-ovl0) aligns scanout width to 32 pixels:
 * (1220 + 31) & ~31 = 1248 pixels * 4 = 4992 bytes per row!
 */
#define LK_FB_BASE           0xfcc2f000ULL
#define LK_FB_SIZE           0x033d0000ULL
#define LK_FB_PITCH          4992u
#define PANEL_W              1220u
#define PANEL_H              2712u

/* Display controller registers (DSI/DISP/OVL) */
#define DISP_MUTEX0_BASE     0x1f801000ULL
#define GCE_BASE             0x1e980000ULL

static inline uint32_t rd32(uint64_t a) { return *(volatile uint32_t *)a; }
static inline void wr32(uint64_t a, uint32_t v) { *(volatile uint32_t *)a = v; }

/* ---- time ---- */

static inline uint64_t dbg_ticks(void)
{
	uint64_t v;
	__asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
	return v;
}

static inline uint64_t dbg_freq(void)
{
	uint64_t v;
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v));
	return v;
}

static inline void dbg_delay_ms(uint32_t ms)
{
	uint64_t until = dbg_ticks() + (dbg_freq() * ms) / 1000;
	while (dbg_ticks() < until) {
		__asm__ volatile("yield");
	}
}

/* ---- watchdog ---- */

static inline void wdt_disable(void)
{
	uint32_t mode = rd32(TOPRGU_MODE);
	wr32(TOPRGU_MODE, (mode & ~1u & 0xffffffu) | TOPRGU_MODE_KEY); /* the top byte is the key: ios-viva */
	wr32(TOPRGU_LENGTH, (1000u << 11) | 0x8u);
	wr32(TOPRGU_RESTART, TOPRGU_RESTART_KEY);
}

/* ---- framebuffer console ---- */

struct fbcon {
	uint64_t base;
	uint32_t pitch;
	uint32_t x, y;
	uint32_t fg, bg;
	uint32_t scale;
	uint32_t silent;        /* the panel belongs to iOS: the text goes only to the log */
	uint32_t alpha_on;
	uint32_t top; /* first row of the text region; above 0 it wraps there, clearing as it goes */
};

static struct fbcon fbc;

static inline void fb_pixel(uint32_t x, uint32_t y, uint32_t color)
{
	if (x >= PANEL_W || y >= PANEL_H) return;
	volatile uint32_t *p = (volatile uint32_t *)(fbc.base + y * fbc.pitch + x * 4);
	*p = color;
}

static inline void fb_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
	for (uint32_t j = y; j < y + h && j < PANEL_H; j++) {
		volatile uint32_t *row = (volatile uint32_t *)(fbc.base + j * fbc.pitch);
		for (uint32_t i = x; i < x + w && i < PANEL_W; i++) {
			row[i] = color;
		}
	}
}

static inline void fbcon_init(uint64_t base, uint32_t pitch, uint32_t clear, uint32_t alpha)
{
	fbc.base = base;
	fbc.pitch = pitch;
	fbc.x = 0;
	fbc.y = 0;
	fbc.fg = 0xffffffffu;
	fbc.bg = 0xff000000u;
	fbc.scale = 2;
	fbc.alpha_on = alpha;
	fbc.top = 0;
	if (clear) {
		fb_rect(0, 0, PANEL_W, PANEL_H, fbc.bg);
	}
}

static inline void fbcon_glyph(char c, uint32_t x, uint32_t y)
{
	if (c < 0x20 || c > 0x7e) c = '?';
	const uint8_t *bitmap = font8x16[c - 0x20];
	uint32_t s = fbc.scale ? fbc.scale : 1;

	for (uint32_t row = 0; row < 16; row++) {
		uint8_t bits = bitmap[row];
		for (uint32_t col = 0; col < 8; col++) {
			uint32_t color = (bits & (0x80 >> col)) ? fbc.fg : fbc.bg;
			for (uint32_t dy = 0; dy < s; dy++) {
				for (uint32_t dx = 0; dx < s; dx++) {
					fb_pixel(x + col * s + dx, y + row * s + dy, color);
				}
			}
		}
	}
}

static inline void fbcon_newline(uint32_t ch)
{
	fbc.x = 0;
	fbc.y += ch;
	if (fbc.y + ch > PANEL_H) fbc.y = fbc.top;
	if (fbc.top) fb_rect(0, fbc.y, PANEL_W, ch, fbc.bg);
}

static inline void fbcon_putc(char c)
{
	if (fbc.silent) {
		return;
	}
	uint32_t s = fbc.scale ? fbc.scale : 1;
	uint32_t cw = 8 * s, ch = 16 * s;

	if (c == '\n') {
		fbcon_newline(ch);
		return;
	}
	if (fbc.x + cw > PANEL_W) {
		fbcon_newline(ch);
	}
	fbcon_glyph(c, fbc.x, fbc.y);
	fbc.x += cw;
}

/* ---- debug print functions ---- */

static inline void dbg_putc(char c)
{
	plog_putc(c);
	fbcon_putc(c);
}

static inline void dbg_puts(const char *s)
{
	while (*s) {
		dbg_putc(*s++);
	}
}

static inline void dbg_hex(uint64_t v, int digits)
{
	static const char hex[] = "0123456789abcdef";
	for (int i = (digits ? digits : 16) - 1; i >= 0; i--) {
		dbg_putc(hex[(v >> (i * 4)) & 0xf]);
	}
}

static inline void dbg_dec(uint64_t v)
{
	char buf[24];
	int i = 0;
	if (v == 0) {
		dbg_putc('0');
		return;
	}
	while (v > 0) {
		buf[i++] = '0' + (v % 10);
		v /= 10;
	}
	while (i > 0) {
		dbg_putc(buf[--i]);
	}
}

#endif /* MTKDBG_H */
