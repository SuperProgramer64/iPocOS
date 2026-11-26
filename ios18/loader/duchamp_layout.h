/*
 * Where the RAM disks go in memory, below topOfKernelData (XNU hands everything above it to the page
 * allocator), and in the boot image. Pure C, tested on the Mac; tools/qemu_duchamp.py uses it too.
 *
 * "RAMDisk" becomes /dev/md0, the root. "RAMDisk1" becomes /dev/md1, a volume for user space to mount
 * (iokit/bsddev/IOKitBSDInit.cpp), which is where stage0 finds the real init.
 */
#ifndef DUCHAMP_LAYOUT_H
#define DUCHAMP_LAYOUT_H

#include <stdint.h>

#define LAYOUT_ALIGN 0x4000ULL

static inline uint64_t layout_align(uint64_t value)
{
	return (value + LAYOUT_ALIGN - 1) & ~(LAYOUT_ALIGN - 1);
}

struct rd_layout {
	uint64_t rd0_pa;
	uint64_t rd1_pa;     /* 0: no second disk */
	uint64_t after;      /* the first free address behind them */
	uint64_t rd1_offset; /* in the boot image, from the first disk's start */
};

static inline struct rd_layout layout_ramdisks(uint64_t top_of_kernel, uint64_t rd0_size, uint64_t rd1_size)
{
	struct rd_layout l;

	l.rd0_pa = layout_align(top_of_kernel);
	l.rd1_offset = layout_align(rd0_size);
	l.rd1_pa = rd1_size ? l.rd0_pa + l.rd1_offset : 0;
	l.after = l.rd0_pa + l.rd1_offset + layout_align(rd1_size);
	return l;
}

/*
 * How many rows of the framebuffer XNU must skip so that the 16 KiB page its first row lies in starts inside the framebuffer.
 * io_map() maps from the start of that page, as normal write-combining memory, which the processor may read ahead of the
 * program. With LK's 0xfcc2f000 and no skip it would map from 0xfcc2c000, inside mblock-34-platform-debug_slbc
 * (0xfcbef000-0xfcc2efff): a reserved, protected range, and an SError (measured). The offset within the page is kept, so
 * the row need not start on a boundary: one row is enough here, and iOS has the panel all but its first line.
 */
#define FB_MAX_SKIPPED_ROWS 512u

static inline uint32_t fb_rows_to_16k(uint64_t base, uint32_t pitch)
{
	for (uint32_t rows = 0; rows < FB_MAX_SKIPPED_ROWS; rows++) {
		if (((base + (uint64_t)rows * pitch) & ~(LAYOUT_ALIGN - 1)) >= base) {
			return rows;
		}
	}
	return 0;
}

#endif /* DUCHAMP_LAYOUT_H */
