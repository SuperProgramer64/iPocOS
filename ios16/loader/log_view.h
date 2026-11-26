/*
 * What of XNU's log reaches the screen. Pure C, tested on the Mac (tests/test_userland_image.py).
 *
 * The log XNU hands back ends with its panic buffer, and that holds the panic's stackshot, which is
 * binary (osfmk/arm/model_dep.c). The screen wants the panic's own line and the text before all that.
 */
#ifndef LOG_VIEW_H
#define LOG_VIEW_H

#include <stdint.h>

#define LOG_PANIC_MARKER        "panic(cpu"
#define LOG_PANIC_BUFFER_MARKER "\n--- panic buffer ---\n"  /* osfmk/arm64/loader_return.c */
#define LOG_PANIC_LINE_MAX      512u

/* How bright a pixel of the panel is, as a letter of the watcher's thumbnail: what is on a screen nobody is looking at. */
static inline char log_thumb_char(uint32_t pixel)
{
	uint32_t b = pixel & 0xff, g = (pixel >> 8) & 0xff, r = (pixel >> 16) & 0xff;
	uint32_t top = r > g ? (r > b ? r : b) : (g > b ? g : b);

	return top < 16 ? ' ' : top < 64 ? '.' : top < 128 ? ':' : top < 200 ? '*' : '#';
}

/* A pixel in the watcher's captures: the high four bits of red, green and blue, in hex. */
static inline void log_pixel_hex(uint32_t pixel, char out[3])
{
	static const char digits[] = "0123456789abcdef";

	out[0] = digits[(pixel >> 20) & 0xf];
	out[1] = digits[(pixel >> 12) & 0xf];
	out[2] = digits[(pixel >> 4) & 0xf];
}

static inline uint64_t log_find(const volatile char *log, uint64_t len, const char *what)
{
	uint64_t n = 0;

	while (what[n]) n++;
	for (uint64_t at = 0; at + n <= len; at++) {
		uint64_t i = 0;

		while (i < n && log[at + i] == what[i]) i++;
		if (i == n) return at;
	}
	return len;
}

/* The first panic line (the kernel's own, in front of any binary): 1 and where it is, or 0. */
static inline int log_find_panic(const volatile char *log, uint64_t len, uint64_t *start, uint64_t *n)
{
	uint64_t at = log_find(log, len, LOG_PANIC_MARKER), end;

	if (at == len) return 0;
	end = at;
	while (end < len && end - at < LOG_PANIC_LINE_MAX && log[end] != '\n') end++;
	*start = at;
	*n = end - at;
	return 1;
}

/* Where the text ends: the panic buffer's start, or the end of the log. */
static inline uint64_t log_text_end(const volatile char *log, uint64_t len)
{
	return log_find(log, len, LOG_PANIC_BUFFER_MARKER);
}

/* Where the last `keep` bytes of text begin: the zone it goes to is a ring smaller than the log. */
static inline uint64_t log_tail_start(uint64_t end, uint64_t keep)
{
	return end > keep ? end - keep : 0;
}

/* What to draw for a byte of the log: itself, a blank for a tab, 0 for nothing at all. */
static inline int log_screen_char(char c)
{
	if (c == '\t') return ' ';
	if (c == '\n' || (c >= 0x20 && c <= 0x7e)) return c;
	return 0;
}

/* How much of the log the watcher may forward in one turn of its loop, which has more to do. */
static inline uint32_t watch_chunk(uint32_t seen, uint32_t len, uint32_t max)
{
	if (seen >= len) return 0;
	return len - seen < max ? len - seen : max;
}

#endif /* LOG_VIEW_H */
