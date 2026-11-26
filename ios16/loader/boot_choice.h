/*
 * What boot_b starts. Pure C, tested on the Mac.
 *
 * LK boots this image with vendor_boot's ramdisk, whose first stage is OrangeFox, and the two slots have the
 * same vendor_boot. So all slot B lacks for its recovery is Linux itself, which this image carries behind the loader.
 *
 * The choice is LK's boot mode:
 *   recovery (`reboot recovery`, the keys, a run of XNU that ended): Linux, and so OrangeFox;
 *   normal (`reboot`, the power button): XNU.
 *
 * Every run of XNU ends in recovery, by itself, so a death does not boot XNU again. A marker left in RAM,
 * the Galaxy A32's way, does not work on this phone: text written to /dev/pmsg0 and /dev/kmsg before a
 * reboot was gone after it, while the zones kept showing the same old panic.
 *
 * LK says which mode it booted in: /chosen/atag,boot, 16 bytes, the third word (2 in recovery).
 * And it obeys /soc/watchdog@1c00a000/reboot-mode, the phone's device tree: offset 0x24, mask 0xf, recovery = 2,
 * a register that survives the reset (measured with `reboot recovery`: OrangeFox in 21 s, and no panic).
 */
#ifndef BOOT_CHOICE_H
#define BOOT_CHOICE_H

#include <stdint.h>

#define TOPRGU_REBOOT_MODE 0x1c00a024ULL
#define BOOT_MODE_NORMAL   0
#define BOOT_MODE_RECOVERY 2

/*
 * A run of XNU under way, in RAM that XNU is not given: the last 64 bytes of the panic log's carve-out. Set by the loader before
 * the jump, cleared when XNU comes back to it. Still set at the next boot: that run never came back (a hang the chip's watchdog
 * ended, or a reset by hand), and the loader goes to OrangeFox -- LK's own reboot mode does not survive the watchdog's reset.
 */
#define RUN_MARK_RUNNING 0x4e55525f554e5821ULL  /* "!XNU_RUN" */

static inline int run_never_came_back(uint64_t mark)
{
	return mark == RUN_MARK_RUNNING;
}

static inline uint32_t reboot_mode_recovery(uint32_t old)
{
	return (old & ~0xfu) | BOOT_MODE_RECOVERY;
}

static inline int atag_boot_mode(const uint8_t *value, uint32_t length)
{
	if (length < 12) {
		return -1;
	}
	return (int)((uint32_t)value[8] | (uint32_t)value[9] << 8 | (uint32_t)value[10] << 16 | (uint32_t)value[11] << 24);
}

/* Anything LK did not call normal is not ours: the bootloader's modes, charging, a tree that does not say. */
static inline int boot_wants_xnu(int mode)
{
	return mode == BOOT_MODE_NORMAL;
}

/* The image header's res2 (0x20): where Android's kernel is in the blob, and how long. */
static inline uint32_t chain_image_offset(uint64_t field)
{
	return (uint32_t)field;
}

static inline uint32_t chain_image_size(uint64_t field)
{
	return (uint32_t)(field >> 32);
}

#endif /* BOOT_CHOICE_H */
