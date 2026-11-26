/*
 * plog: the loader's text in the ramoops console zone, in the format Linux reads back as
 * /sys/fs/pstore/console-ramoops-0 (fs/pstore/ram_core.c, struct persistent_ram_buffer).
 *
 * Zone layout, from the phone (ramoops.mem_address=0x48090000 mem_size=0xe0000 console_size=0x40000
 * pmsg_size=0x10000 on the command line, and ftrace_size=0x1000, which is NOT on it: it is the module's
 * default, /sys/module/ramoops/parameters) and ramoops_probe(): dmesg records get what is left, 0x8f000, and
 * then comes the console zone, at 0x4811f000. Leaving ftrace out put every write of this loader 4 KiB
 * off, inside the zone with no header Linux would read. The recovered files agree on the sizes:
 * console-ramoops-0 is 0x3fff4 bytes (0x40000 - header), pmsg-ramoops-0 is 0xfff4.
 *
 * The header's two counters mean: start = where the next byte goes, size = how many bytes are valid.
 * Linux rejects a zone whose start is above its size, and shows nothing of a zone it rejects.
 *
 * Pure C with no MMIO of its own: tests/test_loader_units.py runs this on the Mac.
 */
#ifndef PLOG_H
#define PLOG_H

#include <stdint.h>

#define RAMOOPS_BASE         0x48090000ULL
#define RAMOOPS_SIZE         0x000e0000u
#define RAMOOPS_CONSOLE_SIZE 0x00040000u
#define RAMOOPS_PMSG_SIZE    0x00010000u
#define RAMOOPS_FTRACE_SIZE  0x00001000u
#define RAMOOPS_SIG          0x43474244u /* "DBGC" */

#ifndef RAMOOPS_CONSOLE
#define RAMOOPS_CONSOLE (RAMOOPS_BASE + RAMOOPS_SIZE - RAMOOPS_PMSG_SIZE - RAMOOPS_FTRACE_SIZE - RAMOOPS_CONSOLE_SIZE)
#endif

struct ramoops_header {
	uint32_t sig;
	uint32_t start;
	uint32_t size;
};

#define PLOG_CAPACITY (RAMOOPS_CONSOLE_SIZE - (uint32_t)sizeof(struct ramoops_header))

static inline void plog_reset(void)
{
	volatile struct ramoops_header *h = (volatile struct ramoops_header *)RAMOOPS_CONSOLE;
	h->sig = RAMOOPS_SIG;
	h->start = 0;
	h->size = 0;
}

static inline void plog_putc(char c)
{
	volatile struct ramoops_header *h = (volatile struct ramoops_header *)RAMOOPS_CONSOLE;
	volatile char *buf = (volatile char *)(RAMOOPS_CONSOLE + sizeof(*h));
	uint32_t at;

	if (h->sig != RAMOOPS_SIG || h->start >= PLOG_CAPACITY || h->size > PLOG_CAPACITY) {
		plog_reset();
	}
	at = h->start;
	buf[at] = c;
	h->start = at + 1 == PLOG_CAPACITY ? 0 : at + 1;
	if (h->size < PLOG_CAPACITY) {
		h->size = h->size + 1;
	}
}

static inline void plog_puts(const char *s)
{
	while (*s) {
		plog_putc(*s++);
	}
}

/*
 * At every loader boot: what is already there stays, if it can be believed. After a death the phone
 * is restarted by hand, and with the active slot still B this loader runs before anyone has read
 * the log; wiping it here would lose the very thing the zone is for.
 */
static inline void plog_resume(void)
{
	volatile struct ramoops_header *h = (volatile struct ramoops_header *)RAMOOPS_CONSOLE;

	if (h->sig != RAMOOPS_SIG || h->start >= PLOG_CAPACITY || h->size > PLOG_CAPACITY || h->start > h->size) {
		plog_reset();
	}
	plog_puts("\n=== loader boot ===\n");
}

#endif /* PLOG_H */
