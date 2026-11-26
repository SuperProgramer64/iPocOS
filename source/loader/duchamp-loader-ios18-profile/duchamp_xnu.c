/*
 * duchamp_xnu.c: Bare-metal Apple XNU / Darwin bootloader for POCO X6 Pro (duchamp, MT6897)
 *
 * Runs straight from MediaTek Little Kernel (LK) via Android Boot Header v4.
 *
 * 1. Finds LK's framebuffer (0xfcc2f000, pitch 4992 = 1248*4, 1220x2712 AMOLED).
 * 2. Copies the Mach-O segments of hakios-kernel to physBase (XNU_PHYS_BASE, duchamp_adt.h).
 * 3. Patches what this phone cannot run (xnu_patch.h): the PL011 console, transparent colours, EOImode.
 * 4. Places the ramdisk, the Apple Device Tree (duchamp_adt.h) and boot_args behind the kernel, all
 *    of them below topOfKernelData: XNU treats what is above it as free memory.
 * 5. Starts a second core to watch XNU (no reset, ever) and jumps with the MMU off, x0 = boot_args PA.
 *
 * Why each of these: docs/black-screen-analysis-2026-11-06.md.
 */
#include <stdint.h>
#include <stddef.h>
#include "mtkdbg.h"
#include "xnu_patch.h"
#include "duchamp_adt.h"
#include "duchamp_layout.h"
#include "log_view.h"
#include "boot_choice.h"
#include "../duchamp-kernel/mtkufs_core.h"
#include "../duchamp-kernel/mtk_spmi_core.h"
#include "../duchamp-kernel/mtk_wdt_core.h"

void *memset(void *s, int c, size_t n)
{
	uint8_t *p = (uint8_t *)s;
	while (n--) *p++ = (uint8_t)c;
	return s;
}

/* MMU off, so all of this is uncached: copying the kernel a byte at a time takes seconds. */
void *memcpy(void *dest, const void *src, size_t n)
{
	uint8_t *d = (uint8_t *)dest;
	const uint8_t *s = (const uint8_t *)src;

	if ((((uintptr_t)d | (uintptr_t)s) & 7) == 0) {
		while (n >= 8) {
			*(volatile uint64_t *)d = *(const volatile uint64_t *)s;
			d += 8;
			s += 8;
			n -= 8;
		}
	}
	while (n--) *d++ = *s++;
	return dest;
}

/* Offsets in the combined boot image */
#define KERNEL_PAYLOAD_OFFSET  0x00100000ULL  /* 1 MiB */
#define RAMDISK_PAYLOAD_OFFSET 0x01400000ULL  /* 20 MiB */
#define IMAGE_RES2_OFFSET      0x20u          /* package_xnu_boot.py: Android's kernel, boot_choice.h */
#define IMAGE_RES3_OFFSET      0x28u          /* package_xnu_boot.py: md0's size */
#define IMAGE_RES4_OFFSET      0x30u          /* package_xnu_boot.py: md1's size, 0 if none */
#define RAMDISK_DEFAULT_SIZE   0x00400000ULL
#define LINK_ADDRESS           0x40000000ULL
#define PAGE_16K               0x4000ULL

#define XNU_SLIDE              (XNU_PHYS_BASE - XNU_VIRT_BASE)
#define BOOT_LINE_LENGTH       1024

#define BOOT_ARG_STRING2(x) #x
#define BOOT_ARG_STRING(x) BOOT_ARG_STRING2(x)
#ifndef XNU_BOOT_ARGS
#ifdef XNU_UFS_BRINGUP
/* All of Darwin, on the real system image: the same line that works in tools/qemu_duchamp.py. fb_beam reads the A32's DSI. */
#define XNU_BOOT_ARGS "debug=0x8 -v cpus=" BOOT_ARG_STRING(XNU_CORES) " keepsyms=1 -enable_kprintf_spam rd=md0 wdt=-1 small_cores_after=0 " \
	"fb_beam=0 serial=3 epoch=" BOOT_ARG_STRING(XNU_EPOCH) XNU_EXTRA_ARGS
#else
#define XNU_BOOT_ARGS "debug=0x8 -v cpus=" BOOT_ARG_STRING(XNU_CORES) " keepsyms=1 -enable_kprintf_spam -noprogress rd=md0 " \
	"unentitled_ios_sim_launch=1 wdt=-1 cs_enforcement_disable=1 amfi_get_out_of_my_way=1 small_cores_after=0"
#endif

#endif /* XNU_BOOT_ARGS */

/* Checkpoint for XNU to come back at (LOADER_CHECKPOINT in start.s, arm_init.c), 0 = none */
#ifndef XNU_CHECKPOINT
#define XNU_CHECKPOINT         0
#endif
/* 1: a second core shows XNU's progress and its log along the bottom of the screen and in pstore */
#ifndef LOADER_WATCH
#define LOADER_WATCH           1
#endif
/* /cpus/cpu@3, a Cortex-A510: XNU is only offered cpu0, so nobody else wants it. */
#define WATCH_MPIDR            0x300ULL
/*
 * XNU_ALL_CORES: the watcher core does the UFS job, then turns itself off and XNU takes it as its eighth. The cost: no live log and
 * no run limit. A run ends with both volume keys held for 3 s (hakios.mtkkeys.c), a panic, or a reset by hand.
 */
#ifndef XNU_ALL_CORES
_Static_assert(XNU_CORES + LOADER_WATCH <= 8, "the watcher keeps a core of its own");
#endif
#ifdef XNU_UFS_BRINGUP
#define XNU_UFS_ON 1
#else
#define XNU_UFS_ON 0
#endif
#define DIAG_STRIP_H           640u
#define DIAG_TOP               (PANEL_H - DIAG_STRIP_H)
/* XNU_FULL_SCREEN: iOS has the whole panel, the watcher writes only to the log, and the strip comes back for a death. */
#ifdef XNU_FULL_SCREEN
#define XNU_SCREEN_ROWS        PANEL_H
#else
#define XNU_SCREEN_ROWS        (LOADER_WATCH ? DIAG_TOP : PANEL_H)
#endif

struct boot_video {
	uint64_t v_baseAddr;
	uint64_t v_display;
	uint64_t v_rowBytes;
	uint64_t v_width;
	uint64_t v_height;
	uint64_t v_depth;
};

/* pexpert/pexpert/arm64/boot.h, revision 2 */
struct boot_args {
	uint16_t revision;
	uint16_t version;
	uint64_t virtBase;
	uint64_t physBase;
	uint64_t memSize;
	uint64_t topOfKernelData;
	struct boot_video video;
	uint32_t machineType;
	uint64_t deviceTreeP;
	uint32_t deviceTreeLength;
	char commandLine[BOOT_LINE_LENGTH];
	uint64_t bootFlags;
	uint64_t memSizeActual;
};

_Static_assert(__builtin_offsetof(struct boot_args, virtBase) == 8, "boot_args");
_Static_assert(__builtin_offsetof(struct boot_args, video) == 40, "boot_args");
_Static_assert(__builtin_offsetof(struct boot_args, deviceTreeP) == 96, "boot_args");
_Static_assert(__builtin_offsetof(struct boot_args, commandLine) == 108, "boot_args");
_Static_assert(__builtin_offsetof(struct boot_args, bootFlags) == 1136, "boot_args");

struct mach_header_64 {
	uint32_t magic;
	uint32_t cputype;
	uint32_t cpusubtype;
	uint32_t filetype;
	uint32_t ncmds;
	uint32_t sizeofcmds;
	uint32_t flags;
	uint32_t reserved;
};

struct load_command {
	uint32_t cmd;
	uint32_t cmdsize;
};

struct segment_command_64 {
	uint32_t cmd;
	uint32_t cmdsize;
	char     segname[16];
	uint64_t vmaddr;
	uint64_t vmsize;
	uint64_t fileoff;
	uint64_t filesize;
	uint32_t maxprot;
	uint32_t initprot;
	uint32_t nsects;
	uint32_t flags;
};

extern char _start[];
extern void jump_to_xnu(uint64_t entry_pa, uint64_t boot_args_pa) __attribute__((noreturn));
extern void loader_return_entry(void);
extern void watcher_entry(void);
extern int64_t psci_cpu_on(uint64_t mpidr, uint64_t entry_pa, uint64_t context);
extern void mmu_on(uint64_t l1_table_pa);

#define rsr(r) ({ uint64_t _v; __asm__ volatile("mrs %0, " r : "=r"(_v)); _v; })
#define wsr(r, v) __asm__ volatile("msr " r ", %0" : : "r"((uint64_t)(v)))

static uint64_t current_el(void)
{
	return (rsr("CurrentEL") >> 2) & 3;
}

static uint64_t sctlr_cur(void)
{
	return current_el() == 2 ? rsr("sctlr_el2") : rsr("sctlr_el1");
}

static void __attribute__((noreturn)) halt(void)
{
	for (;;) {
		__asm__ volatile("wfe");
	}
}

static void dcache_clean_range(uint64_t start, uint64_t end)
{
	/* LK hands over with MMU/D-cache off: every access is already non-cacheable and
	 * "dc cvac" on this SoC aborts (ESR 0x92000000 at 0x80000000). Only clean if the
	 * D-cache is actually on (SCTLR.M and SCTLR.C). */
	if ((sctlr_cur() & 0x5) != 0x5) {
		__asm__ volatile("dsb sy" ::: "memory");
		return;
	}
	start &= ~63ULL;
	for (uint64_t p = start; p < end; p += 64) {
		__asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

/* ---- faults, and XNU coming back ---- */

void fbdiag_fault(uint64_t vec, uint64_t esr, uint64_t elr, uint64_t far)
{
	fbc.fg = 0xffff4040u;
	dbg_puts("\n\n[FAULT] cpu=0x");
	dbg_hex(rsr("mpidr_el1"), 8);
	dbg_puts(" EL=");
	dbg_dec(current_el());
	dbg_puts(" Vector=0x");
	dbg_hex(vec, 4);
	dbg_puts(" ESR=0x");
	dbg_hex(esr, 8);
	dbg_puts(" ELR=0x");
	dbg_hex(elr, 10);
	dbg_puts(" FAR=0x");
	dbg_hex(far, 10);
	dbg_puts("\n[HALT] Frozen. Hold Power + Vol Down for fastboot: the log stays in RAM.\n");
	halt();
}

static volatile uint64_t watcher_stop __attribute__((aligned(64)));

#define LOG_SCREEN_TAIL 1024u

/*
 * With Android's kernel in this image a reset ends in OrangeFox (boot_choice.h), so a run can end by
 * itself: this long after a death, for the screen to be read, or after this long at all, for a hang.
 * Without it a reset would only come back here, in a slot with no way out: then every stop is a WFE.
 */
#define RESET_AFTER_DEATH_MS   30000u
#ifndef XNU_RUN_LIMIT_S
#ifdef XNU_UFS_BRINGUP
#define XNU_RUN_LIMIT_S        420u
#else
#define XNU_RUN_LIMIT_S        240u
#endif
#endif

extern int64_t psci_system_reset(void);
static uint64_t can_reset __attribute__((aligned(64)));

/* Returns only if the firmware refused. */
#define RUN_MARK ((volatile uint64_t *)(PANIC_LOG_BASE + PANIC_LOG_SIZE - 64))

static void run_mark_set(uint64_t value)
{
	*RUN_MARK = value;
	__asm__ volatile("dc civac, %0; dsb sy" :: "r"(RUN_MARK) : "memory");
}

#ifdef XNU_HW_WATCHDOG
static void wdt_arm(uint32_t seconds)
{
	wr32(MTK_WDT_BASE + MTK_WDT_LENGTH, mtk_wdt_length(seconds));
	wr32(MTK_WDT_BASE + MTK_WDT_RESTART, MTK_WDT_RESTART_KEY);
	wr32(MTK_WDT_BASE + MTK_WDT_MODE, mtk_wdt_mode_on(rd32(MTK_WDT_BASE + MTK_WDT_MODE)));
}
#endif

static void reset_to_recovery(void)
{
	wr32(TOPRGU_REBOOT_MODE, reboot_mode_recovery(rd32(TOPRGU_REBOOT_MODE)));
	psci_system_reset();
}
#define LOG_PSTORE_TAIL 0x20000u /* half the zone: the live log the watcher wrote keeps the other half */

static void strip_begin(uint32_t bg, uint32_t fg)
{
	fbc.silent = 0;
	fb_rect(0, DIAG_TOP, PANEL_W, DIAG_STRIP_H, bg);
	fbc.bg = bg;
	fbc.fg = fg;
	fbc.scale = 1;
	fbc.top = DIAG_TOP;
	fbc.x = 0;
	fbc.y = DIAG_TOP;
}

/*
 * The end of the text into pstore, then the death itself, so that it is the last thing there. The
 * bottom strip of the panel gets the panic's own line, large, then the end of the text. XNU's console
 * above stays as it is: it holds what happened, and the panic buffer at the log's end holds a binary
 * stackshot, which is left out of both: in the ring it would only push the text out.
 */
static void show_kernel_log(uint64_t log_pa, uint64_t len)
{
	const volatile char *log = (const volatile char *)log_pa;
	uint64_t at, n, end;

	strip_begin(0xff1a001au, 0xffff88ffu);
	if (!log_pa || !len || len > 0x180000) {
		dbg_puts("(no kernel log)\n");
		return;
	}
	end = log_text_end(log, len);
	for (uint64_t i = log_tail_start(end, LOG_PSTORE_TAIL); i < end; i++) {
		plog_putc(log[i]);
	}
	if (log_find_panic(log, len, &at, &n)) {
		uint32_t fg = fbc.fg;

		plog_puts("\n=== death: ");
		for (uint64_t i = 0; i < n; i++) {
			plog_putc(log[at + i]);
		}
		plog_putc('\n');

		fbc.scale = 2;
		fbc.fg = 0xffff5050u;
		for (uint64_t i = 0; i < n; i++) {
			int c = log_screen_char(log[at + i]);

			if (c) fbcon_putc((char)c);
		}
		fbcon_putc('\n');
		fbc.scale = 1;
		fbc.fg = fg;
		fbc.top = fbc.y; /* the text below wraps under this line and never over it */
	}
	for (uint64_t i = log_tail_start(end, LOG_SCREEN_TAIL); i < end; i++) {
		int c = log_screen_char(log[i]);

		if (c) fbcon_putc((char)c);
	}
}

void xnu_checkpoint_return(uint64_t a0, uint64_t a1, uint64_t reason, uint64_t code,
                           uint64_t elr, uint64_t far, uint64_t lr, uint64_t sp)
{
	/* the watchdog first: what follows (the log, the 30 s on the screen) takes longer than its period */
	run_mark_set(0);
	wdt_disable();
	watcher_stop = 1;
	dbg_delay_ms(100);

	fbc.top = 0;
	fbc.scale = 2;
	fbc.x = 16;
	fbc.y = 40;

	if (reason == 2) {
		/* LOADER_CHECKPOINT reached */
		fb_rect(0, 0, PANEL_W, 300, 0xff002a11u);
		fbc.fg = 0xff00ff66u;
		fbc.bg = 0xff002a11u;

		dbg_puts("====================================================\n");
		dbg_puts(" [CHECKPOINT REACHED] Checkpoint: ");
		dbg_dec(code);
		dbg_puts("\n Stage: ");
		if (code == 1) dbg_puts("start_first_cpu entry (Physical AArch64)\n");
		else if (code == 2) dbg_puts("Vectors set & OSLAR unlocked\n");
		else if (code == 3) dbg_puts("Bootstrap page tables built (V=P + KVA)\n");
		else if (code == 4) dbg_puts("TCR/TTBR0/TTBR1/MAIR ready (Pre-MMU)\n");
		else if (code == 5) dbg_puts("MMU ENABLED (Virtual Memory active!)\n");
		else if (code == 10) dbg_puts("arm_init() in C entered!\n");
		else if (code == 11) dbg_puts("PE_init_platform (ADT parsed)\n");
		else if (code == 17) dbg_puts("arm_vm_init complete (Kernel VM ready)\n");
		else if (code == 18) dbg_puts("serial_init returned\n");
		else if (code == 19) dbg_puts("KPRINTF startup done\n");
		else if (code == 20) dbg_puts("PE_create_console (-v video console)\n");
		else dbg_puts("Advancing through bootstrap\n");
		dbg_puts("====================================================\n");
	} else if (reason == 1) {
		/* Early exception in XNU */
		fb_rect(0, 0, PANEL_W, 300, 0xff440000u);
		fbc.fg = 0xffffffffu;
		fbc.bg = 0xff440000u;

		dbg_puts("====================================================\n");
		dbg_puts(" [XNU EARLY EXCEPTION]\n");
		dbg_puts(" ESR=0x"); dbg_hex(code, 8);
		dbg_puts(" ELR=0x"); dbg_hex(elr, 16);
		dbg_puts("\n FAR=0x"); dbg_hex(far, 16);
		dbg_puts(" LR=0x"); dbg_hex(lr, 16);
		dbg_puts("\n SP=0x"); dbg_hex(sp, 16);
		dbg_puts("\n====================================================\n");
		show_kernel_log(a0, a1);
	} else {
		/* XNU panic or orderly return to loader (reason == 0): its console stays on the screen */
		show_kernel_log(a0, a1);
	}

	dbg_puts("\n=== run ended: reason ");
	dbg_dec(reason);
	dbg_puts(" code 0x");
	dbg_hex(code, 8);
	dbg_puts(" elr 0x");
	dbg_hex(elr, 16);
	dbg_puts(" far 0x");
	dbg_hex(far, 16);
	dbg_puts(" ===\n");
	if (can_reset) {
		dbg_puts("[END] OrangeFox in 30 s, with this log in /sys/fs/pstore.\n");
		dbg_delay_ms(RESET_AFTER_DEATH_MS);
		reset_to_recovery();
		dbg_puts("[HALT] The reset was refused. Hold Power + Vol Down for fastboot.\n");
	} else {
		dbg_puts("[HALT] Frozen. Hold Power + Vol Down for fastboot.\n");
	}
	halt();
}

/* ---- LK's framebuffer ---- */

static uint32_t be32p(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* A property of LK's device tree by name (these names occur once), and its length; NULL if none. */
static const uint8_t *fdt_prop(uint64_t dtb, const char *name, uint32_t *length)
{
	const uint8_t *fdt = (const uint8_t *)dtb;

	if (dtb < 0x40000000ULL || dtb >= 0x340000000ULL || (dtb & 3) || be32p(fdt) != 0xd00dfeedu) {
		return 0;
	}
	const uint8_t *p = fdt + be32p(fdt + 8);
	const char *strings = (const char *)fdt + be32p(fdt + 12);
	const uint8_t *limit = fdt + be32p(fdt + 4);

	while (p < limit) {
		uint32_t tok = be32p(p);

		p += 4;
		if (tok == 1) {         /* FDT_BEGIN_NODE */
			while (*p) p++;
			p = (const uint8_t *)(((uintptr_t)p + 4) & ~3UL);
		} else if (tok == 3) {  /* FDT_PROP */
			uint32_t len = be32p(p);
			const uint8_t *val = p + 8;

			if (xnu_str_eq(strings + be32p(p + 4), name)) {
				*length = len;
				return val;
			}
			p = (const uint8_t *)(((uintptr_t)val + len + 3) & ~3UL);
		} else if (tok != 2 && tok != 4) {
			break;
		}
	}
	return 0;
}

/* fb_base from LK's /chosen/atag,videolfb (raw LE struct); 0 if there is none. */
static uint64_t videolfb_base(uint64_t dtb)
{
	uint32_t length = 0;
	const uint8_t *value = fdt_prop(dtb, "atag,videolfb", &length);

	return value && length >= 8 ? xnu_rd64(value) : 0;
}

/* The mode LK booted in, /chosen/atag,boot; -1 if it does not say. */
static int lk_boot_mode(uint64_t dtb)
{
	uint32_t length = 0;
	const uint8_t *value = fdt_prop(dtb, "atag,boot", &length);

	return value ? atag_boot_mode(value, length) : -1;
}

/* ---- the GIC as XNU needs to find it ---- */

/*
 * EOImode (ICC_CTLR_EL1 bit 1): with it set ICC_EOIR1_EL1 only drops the running priority, and the
 * interrupt stays active until a write to ICC_DIR_EL1. XNU writes only EOIR, so it would take one
 * timer interrupt and never another (A32: ATF/GenieZone leaves it set). Must run on XNU's core.
 */
static void gic_fix_eoimode(void)
{
	uint64_t sre, ctlr;

	if (current_el() == 2) {
		__asm__ volatile("msr icc_sre_el2, %0; isb" :: "r"(rsr("icc_sre_el2") | 9));
	}
	sre = rsr("icc_sre_el1");
	if (!(sre & 1)) {
		__asm__ volatile("msr icc_sre_el1, %0; isb" :: "r"(sre | 1));
		sre = rsr("icc_sre_el1");
	}
	dbg_puts("  ICC_SRE_EL1=0x");
	dbg_hex(sre, 2);
	if (!(sre & 1)) {
		dbg_puts(": no system register interface from here\n");
		return;
	}
	ctlr = rsr("icc_ctlr_el1");
	dbg_puts(" ICC_CTLR_EL1=0x");
	dbg_hex(ctlr, 8);
	if (ctlr & 2) {
		__asm__ volatile("msr icc_ctlr_el1, %0; isb" :: "r"(ctlr & ~2ULL));
		dbg_puts(" (EOImode was set: cleared)");
	}
	dbg_puts("\n");
}

/* ---- the second core ---- */

static struct xnu_syms ks;
static volatile uint64_t watcher_up __attribute__((aligned(64)));
static uint64_t watch_l1[512] __attribute__((aligned(4096)));
static uint64_t watch_l2_low[512] __attribute__((aligned(4096)));
static uint64_t watch_l2_kernel[512] __attribute__((aligned(4096)));
static uint64_t watch_l2_fb[512] __attribute__((aligned(4096)));
static uint64_t watch_l2_io[512] __attribute__((aligned(4096)));

#define BLOCK_NORMAL    (1ULL | (1ULL << 2) | (3ULL << 8) | (1ULL << 10))       /* attr 1, inner shareable */
#define BLOCK_DEVICE    (1ULL | (1ULL << 10) | (3ULL << 53))                    /* attr 0, no execute */
#define BLOCK_NX        (3ULL << 53)
#define BLOCK_2M        0x200000ULL
#define UFS_HC_BASE     0x112b0000ULL   /* /soc/ufshci@112b0000 */

/*
 * Only what the watcher reads, in 2 MiB blocks. A wider map would let the core's speculation wander
 * into the firmware's reserved regions (0x9f06f000 and up, /proc/iomem), and MediaTek's memory
 * protection may answer that with a reset.
 */
static void watcher_map(void)
{
	watch_l1[0] = (uint64_t)watch_l2_io | 3;
	watch_l2_io[(UFS_HC_BASE & ~(BLOCK_2M - 1)) >> 21] = (UFS_HC_BASE & ~(BLOCK_2M - 1)) | BLOCK_DEVICE;
	/* the reboot mode, for the run limit (reset_to_recovery) */
	watch_l2_io[(TOPRGU_REBOOT_MODE & ~(BLOCK_2M - 1)) >> 21] = (TOPRGU_REBOOT_MODE & ~(BLOCK_2M - 1)) | BLOCK_DEVICE;
#ifdef XNU_INPUT_PROBE
	/* PMIF and the keypad (0x1c00e000 is in TOPRGU's block). No clock gate on either: clk26m and the always-on domain */
	watch_l2_io[(MTK_PMIF_BASE & ~(BLOCK_2M - 1)) >> 21] = (MTK_PMIF_BASE & ~(BLOCK_2M - 1)) | BLOCK_DEVICE;
#endif
	watch_l1[1] = (uint64_t)watch_l2_low | 3;
	watch_l1[XNU_PHYS_BASE >> 30] = (uint64_t)watch_l2_kernel | 3;
	watch_l1[3] = (uint64_t)watch_l2_fb | 3;
	/* the loader's first 2 MiB: code, data and stacks */
	watch_l2_low[0] = LINK_ADDRESS | BLOCK_NORMAL;
	/* ramoops: device, so that what is written is in RAM at once and survives a reset */
	watch_l2_low[((RAMOOPS_BASE & ~(BLOCK_2M - 1)) - LINK_ADDRESS) >> 21] = (RAMOOPS_BASE & ~(BLOCK_2M - 1)) | BLOCK_DEVICE;
	/* the first GiB of the window: the kernel and its log are at its start */
	for (uint64_t pa = XNU_PHYS_BASE; pa < XNU_PHYS_BASE + (512 * BLOCK_2M); pa += BLOCK_2M) {
		watch_l2_kernel[(pa - XNU_PHYS_BASE) >> 21] = pa | BLOCK_NORMAL | BLOCK_NX;
	}
	for (uint64_t pa = fbc.base & ~(BLOCK_2M - 1); pa < fbc.base + LK_FB_SIZE && pa < 0x100000000ULL; pa += BLOCK_2M) {
		watch_l2_fb[(pa - 0xc0000000ULL) >> 21] = pa | BLOCK_DEVICE;
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

/*
 * /soc/ufshci@112b0000, mediatek,mt8183-ufshci. What LK left it doing, for the driver that comes
 * next: this only reads, and on this core, so that if the block's clock is off and the bus hangs,
 * XNU runs on and only the line below this one is missing. A register at a time, each said at once.
 */
static void ufs_reg(const char *name, uint32_t reg)
{
	dbg_puts(" ");
	dbg_puts(name);
	dbg_puts("=");
	dbg_hex(rd32(UFS_HC_BASE + reg), 8);
}

static void ufs_probe(void)
{
	dbg_puts("[ufs] read only:");
	ufs_reg("CAP", 0x00);
	ufs_reg("MCQCAP", 0x04);
	ufs_reg("VER", 0x08);
	ufs_reg("HCS", 0x30);
	ufs_reg("HCE", 0x34);
	dbg_puts("\n[ufs]");
	ufs_reg("IS", 0x20);
	ufs_reg("IE", 0x24);
	ufs_reg("UTRLBA", 0x50);
	ufs_reg("UTRLBAU", 0x54);
	ufs_reg("DBR", 0x58);
	ufs_reg("RSR", 0x60);
	ufs_reg("MEM_CFG", 0x300);
	dbg_puts("\n");
}

/* The boot core's timer frequency. This core's own CNTFRQ_EL0 is only reported, never trusted. */
static uint64_t watch_freq __attribute__((aligned(64)));

#define UIC_LINK_STARTUP 0x16u

static int ufs_wait(uint32_t reg, uint32_t mask, uint32_t want, uint32_t ms)
{
	uint64_t until = dbg_ticks() + watch_freq / 1000 * ms;

	while (dbg_ticks() < until) {
		if ((rd32(UFS_HC_BASE + reg) & mask) == want) {
			return 1;
		}
		__asm__ volatile("yield");
	}
	return 0;
}

extern int64_t smc_call(uint64_t fn, uint64_t a1, uint64_t a2);
extern void psci_cpu_off(void) __attribute__((noreturn));

/* MTK_SIP_UFS_CONTROL, the number in the phone's ufs-mediatek-mod.ko */
static int64_t mtk_sip_ufs(uint64_t cmd, uint64_t arg)
{
	return smc_call(0xc2000276ULL, cmd, arg);
}

#define UFS_PHY_BASE 0x112a0000ULL

static void phy_bits(uint32_t reg, uint32_t set, uint32_t clear)
{
	wr32(UFS_PHY_BASE + reg, (rd32(UFS_PHY_BASE + reg) & ~clear) | set);
}

/* A UIC command, bounded. Returns the result code (0 is success), or -1 on no answer; *out gets ARG3. */
static int uic_cmd(uint32_t op, uint32_t arg1, uint32_t arg3, uint32_t *out)
{
	if (!ufs_wait(0x30, 8, 8, 100)) {
		return -1;
	}
	wr32(UFS_HC_BASE + 0x20, 1u << 10);
	wr32(UFS_HC_BASE + 0x94, arg1);
	wr32(UFS_HC_BASE + 0x98, 0);
	wr32(UFS_HC_BASE + 0x9c, arg3);
	wr32(UFS_HC_BASE + 0x90, op);
	if (!ufs_wait(0x20, 1u << 10, 1u << 10, 1000)) {
		return -1;
	}
	if (out) {
		*out = rd32(UFS_HC_BASE + 0x9c);
	}
	return (int)(rd32(UFS_HC_BASE + 0x98) & 0xff);
}

#define UIC_DME_GET 0x01u
#define UIC_DME_SET 0x02u

static void dme_set_said(const char *name, uint32_t attr, uint32_t value)
{
	int r = uic_cmd(UIC_DME_SET, attr << 16, value, 0);

	dbg_puts("[ufs] ");
	dbg_puts(name);
	dbg_puts(r == 0 ? " set\n" : " FAILED\n");
}

/*
 * LK leaves the host off (HCE 0, measured). The order of Linux's ufs-mediatek, read for that and not copied:
 * device reset, M-PHY active, host enable, UniPro attributes, link startup. Each step said at once, each wait bounded,
 * on this core. It never touches the transfer or task lists: no command reaches the device, so nothing here
 * can write the flash. Off unless asked for: XNU_UFS_BRINGUP.
 */
static int ufs_bringup(void)
{
	uint32_t value = 0;

	dbg_puts("[ufs] bring-up: IP=");
	dbg_hex(rd32(UFS_HC_BASE + 0x2240), 8);
	dbg_puts(" REFCLK=");
	dbg_hex(rd32(UFS_HC_BASE + 0x144), 8);
	dbg_puts("\n");
	wr32(UFS_HC_BASE + 0x144, 1);
	dbg_puts(ufs_wait(0x144, 2, 2, 20) ? "[ufs] refclk ack\n" : "[ufs] refclk NO ACK\n");

	/* device reset: low at least 10 us, then 10 ms to answer */
	int64_t low = mtk_sip_ufs(2, 0);
	dbg_delay_ms(1);
	int64_t high = mtk_sip_ufs(2, 1);
	dbg_delay_ms(15);
	dbg_puts(low == 0 && high == 0 ? "[ufs] device reset done\n" : "[ufs] device reset answered non-zero\n");

	/* M-PHY active: phy-mtk-ufs's order */
	phy_bits(0x008c, 1u << 11, (1u << 10) | (1u << 9) | (1u << 8));
	phy_bits(0xb044, 1u << 18, (1u << 17) | (1u << 20) | (1u << 19));
	phy_bits(0xa0ac, 1u << 1, 1u << 0);
	dbg_delay_ms(1);
	phy_bits(0xa09c, 0, 1u << 18);
	dbg_puts("[ufs] M-PHY active\n");

	wr32(UFS_HC_BASE + 0x140, rd32(UFS_HC_BASE + 0x140) | 0x80);
	wr32(UFS_HC_BASE + 0x34, 1);
	dbg_puts(ufs_wait(0x34, 1, 1, 100) ? "[ufs] HCE up, HCS=" : "[ufs] HCE did NOT come up, HCS=");
	dbg_hex(rd32(UFS_HC_BASE + 0x30), 8);
	dbg_puts("\n");
	if (!(rd32(UFS_HC_BASE + 0x34) & 1)) {
		return 0;
	}
	dbg_puts(ufs_wait(0x30, 8, 8, 100) ? "[ufs] UIC ready\n" : "[ufs] UIC NOT ready\n");

	dme_set_said("VS_UNIPROPOWERDOWNCONTROL", 0xd0a8, 0);
	dme_set_said("PA_LOCAL_TX_LCC_ENABLE", 0x155e, 0);
	if (uic_cmd(UIC_DME_GET, 0xd0a6u << 16, 0, &value) == 0) {
		dme_set_said("VS_SAVEPOWERCONTROL", 0xd0a6, value & ~(1u << 6));
	}

	for (int attempt = 0; attempt < 3; attempt++) {
		wr32(UFS_HC_BASE + 0x20, rd32(UFS_HC_BASE + 0x20));
		int r = uic_cmd(UIC_LINK_STARTUP, 0, 0, 0);

		dbg_puts("[ufs] link startup ");
		dbg_dec((uint64_t)attempt);
		dbg_puts(r == 0 ? " OK" : r < 0 ? " TIMEOUT" : " failed");
		dbg_puts(" IS=");
		dbg_hex(rd32(UFS_HC_BASE + 0x20), 8);
		dbg_puts(" HCS=");
		dbg_hex(rd32(UFS_HC_BASE + 0x30), 8);
		dbg_puts(" PA=");
		dbg_hex(rd32(UFS_HC_BASE + 0x38), 8);
		dbg_puts(" DL=");
		dbg_hex(rd32(UFS_HC_BASE + 0x3c), 8);
		dbg_puts("\n");
		if (rd32(UFS_HC_BASE + 0x30) & 1) {
			dbg_puts("[ufs] DEVICE PRESENT\n");
			return 1;
		}
		dbg_delay_ms(10);
	}
	return 0;
}

/*
 * Reading, by one slot and polling. Runs on the watcher core BEFORE that core turns its MMU on: all memory is uncached
 * for both cores, so what the host writes by DMA is what is read, with no cache to keep in step.
 * Everything goes through mtkufs_core.h: no command is sent that its whitelist did not build, and that only ever
 * builds reads of UFS_DATA_LUN. The host's list has one doorbell, here, and no other way in.
 */
#define UFS_DATA_LUN    2u                       /* sdc: userdata. Checked below by its GPT, not trusted */
#define UFS_LUN_MASK (1u << UFS_DATA_LUN)
#define UFS_PRDT_ROWS   8u
#define UFS_CHUNK_BYTES (UFS_PRDT_ROWS * MTKUFS_PRDT_MAX_BYTES)
#define UFS_GPT_BLOCKS  16u
#define UFS_TABLE_OFFSET 0x60000u                /* package_xnu_boot.py; the room up to the kernel at 1 MiB */
#define UFS_TABLE_ROOM   0x9fff0u
#define VAR_TABLE_RECORD 0xffff0u               /* package_xnu_boot.py: magic, size, offset in the image of /data/xnu/var.hfs's table */
#define VAR_TABLE_MAGIC  0x4c425456u             /* "VTBL" */

static uint8_t ufs_list[1024] __attribute__((aligned(1024)));
static uint8_t ufs_desc[MTKUFS_PRDT_OFFSET + UFS_PRDT_ROWS * 16u] __attribute__((aligned(128)));
static uint8_t ufs_block[UFS_GPT_BLOCKS * MTKUFS_BLOCK] __attribute__((aligned(4096)));
static uint8_t ufs_tag;

static void ufs_say_failure(const char *what)
{
	dbg_puts("[ufs] ");
	dbg_puts(what);
	dbg_puts(" OCS=");
	dbg_hex(mtkufs_le32(ufs_list + 8), 8);
	dbg_puts(" IS=");
	dbg_hex(rd32(UFS_HC_BASE + 0x20), 8);
	dbg_puts(" HCS=");
	dbg_hex(rd32(UFS_HC_BASE + 0x30), 8);
	dbg_puts(" DBR=");
	dbg_hex(rd32(UFS_HC_BASE + 0x58), 8);
	dbg_puts(" resp ");
	dbg_hex(mtkufs_le32(ufs_desc + MTKUFS_UPIU_SIZE), 8);
	dbg_puts(" ");
	dbg_hex(mtkufs_le32(ufs_desc + MTKUFS_UPIU_SIZE + 4), 8);
	dbg_puts(" sense");
	/* after the header: two bytes of length, then the sense data. Key at +2, ASC at +12, ASCQ at +13 */
	for (uint32_t i = 32; i < 50; i++) {
		dbg_puts(" ");
		dbg_hex(ufs_desc[MTKUFS_UPIU_SIZE + i], 2);
	}
	dbg_puts("\n");
}

/* The descriptor is ready: ring, wait, 1 if the host says it went. */
static int ufs_ring(int direction, uint32_t rows, uint32_t ms)
{
	mtkufs_zero(ufs_desc + MTKUFS_UPIU_SIZE, MTKUFS_UPIU_SIZE);
	mtkufs_utrd_fill(ufs_list, (uint64_t)ufs_desc, direction, rows);
	wr32(UFS_HC_BASE + 0x20, rd32(UFS_HC_BASE + 0x20));
	__asm__ volatile("dsb sy" ::: "memory");
	wr32(UFS_HC_BASE + 0x58, 1);
	if (!ufs_wait(0x58, 1, 0, ms)) {
		ufs_say_failure("slot did not finish:");
		wr32(UFS_HC_BASE + 0x5c, 0);             /* UTRLCLR: 0 clears the slot */
		return 0;
	}
	if ((mtkufs_le32(ufs_list + 8) & 0xff) != 0) {
		ufs_say_failure("host refused:");
		return 0;
	}
	return 1;
}

/* A read of this one unit into pa: 1, or 0 said in the log. */
static int ufs_read(uint32_t lba, uint32_t blocks, uint64_t pa)
{
	uint8_t cdb[16];
	uint32_t bytes = blocks * MTKUFS_BLOCK;
	int rows;

	mtkufs_cdb_read10(cdb, lba, (uint16_t)blocks);
	rows = mtkufs_prdt_fill(ufs_desc + MTKUFS_PRDT_OFFSET, UFS_PRDT_ROWS, pa, bytes);
	if (rows < 0) {
		return 0;
	}
	/* A device just reset answers its first commands with UNIT ATTENTION: those are retried. */
	for (int attempt = 0; attempt < 5; attempt++) {
		int status;

		if (mtkufs_upiu_command(ufs_desc, UFS_DATA_LUN, ++ufs_tag, cdb, MTKUFS_DIR_IN, bytes, UFS_LUN_MASK) != 0) {
			dbg_puts("[ufs] the whitelist refused a command\n");
			return 0;
		}
		if (!ufs_ring(MTKUFS_DIR_IN, (uint32_t)rows, 5000)) {
			return 0;
		}
		status = mtkufs_response_status(ufs_desc + MTKUFS_UPIU_SIZE);
		if (status == 0) {
			return 1;
		}
		ufs_say_failure("read answered:");
		if (status != 2) {
			return 0;
		}
		dbg_delay_ms(100);
	}
	ufs_say_failure("read still refused:");
	return 0;
}

/* The list goes in, the host starts it, the device answers NOP and finishes its own initialisation. */
static int ufs_device_ready(void)
{
	int answered = 0;

	wr32(UFS_HC_BASE + 0x50, (uint32_t)(uint64_t)ufs_list);
	wr32(UFS_HC_BASE + 0x54, (uint32_t)((uint64_t)ufs_list >> 32));
	if (!ufs_wait(0x30, 2, 2, 100)) {
		dbg_puts("[ufs] transfer list NOT ready\n");
		return 0;
	}
	wr32(UFS_HC_BASE + 0x60, 1);
	for (int attempt = 0; attempt < 10 && !answered; attempt++) {
		mtkufs_upiu_nop(ufs_desc, ++ufs_tag);
		answered = ufs_ring(MTKUFS_DIR_NONE, 0, 100) && ufs_desc[MTKUFS_UPIU_SIZE] == 0x20;
		if (!answered) {
			dbg_delay_ms(10);
		}
	}
	dbg_puts(answered ? "[ufs] NOP answered\n" : "[ufs] no answer to NOP\n");
	if (!answered) {
		return 0;
	}
	mtkufs_upiu_set_device_init(ufs_desc, ++ufs_tag);
	if (!ufs_ring(MTKUFS_DIR_NONE, 0, 500) || mtkufs_query_flag(ufs_desc + MTKUFS_UPIU_SIZE) < 0) {
		ufs_say_failure("fDeviceInit not set:");
		return 0;
	}
	for (int i = 0; i < 300; i++) {
		mtkufs_upiu_read_device_init(ufs_desc, ++ufs_tag);
		if (!ufs_ring(MTKUFS_DIR_NONE, 0, 500)) {
			return 0;
		}
		if (mtkufs_query_flag(ufs_desc + MTKUFS_UPIU_SIZE) == 0) {
			dbg_puts("[ufs] device initialised after ");
			dbg_dec((uint64_t)i * 10);
			dbg_puts(" ms\n");
			return 1;
		}
		dbg_delay_ms(10);
	}
	dbg_puts("[ufs] fDeviceInit never cleared\n");
	return 0;
}

static uint64_t ufs_part_first;

static int ufs_find_userdata(void)
{
	uint64_t last = 0;

	if (!ufs_read(1, UFS_GPT_BLOCKS, (uint64_t)ufs_block)) {
		return 0;
	}
	if (mtkufs_gpt_find(ufs_block, sizeof(ufs_block), MTKUFS_BLOCK, "userdata", &ufs_part_first, &last) != 0) {
		dbg_puts("[ufs] no believable userdata in this unit's GPT\n");
		return 0;
	}
	dbg_puts("[ufs] userdata blocks 0x");
	dbg_hex(ufs_part_first, 10);
	dbg_puts("-0x");
	dbg_hex(last, 10);
	dbg_puts("\n");
	return 1;
}

/* What tools/duchamp_extents.py found on the phone: each extent's first block must still say what it did then. */
static int ufs_check_extents(const uint8_t *table, int count, int rows_to_check)
{
	for (int i = 0; i < count && i < rows_to_check; i++) {
		struct mtkufs_extent e = mtkufs_table_row(table, (uint32_t)i);

		if (!ufs_read((uint32_t)(ufs_part_first + e.physical / MTKUFS_BLOCK), 1, (uint64_t)ufs_block)) {
			return 0;
		}
		if (mtkufs_crc32(ufs_block, MTKUFS_BLOCK) != e.crc) {
			dbg_puts("[ufs] extent ");
			dbg_dec((uint64_t)i);
			dbg_puts(" does not hold what the table says: the file moved?\n");
			return 0;
		}
	}
	dbg_puts("[ufs] extents checked: ");
	dbg_dec((uint64_t)(rows_to_check < count ? rows_to_check : count));
	dbg_puts(" of ");
	dbg_dec((uint64_t)count);
	dbg_puts("\n");
	return 1;
}

/* ---- the gear: PWM at 3 Mb/s is where the link starts, HS is what the phone's Android uses ---- */

#define PA_ACTIVETXDATALANES    0x1560u
#define PA_CONNECTEDTXDATALANES 0x1561u
#define PA_TXGEAR               0x1568u
#define PA_TXTERMINATION        0x1569u
#define PA_HSSERIES             0x156au
#define PA_PWRMODE              0x1571u
#define PA_ACTIVERXDATALANES    0x1580u
#define PA_CONNECTEDRXDATALANES 0x1581u
#define PA_RXGEAR               0x1583u
#define PA_RXTERMINATION        0x1584u
#define PA_MAXRXHSGEAR          0x1587u
#define PA_TACTIVATE            0x15a8u
#define PA_PWRMODEUSERDATA0     0x15b0u
#define PA_TXHSADAPTTYPE        0x15d4u
#define DME_LOCALFC0PROTECTION  0xd041u
#define DME_LOCALTC0REPLAY      0xd042u
#define DME_LOCALAFC0REQ        0xd043u
#define UFS_RATE_B              2u
#define UFS_FAST_MODE           1u
#define UFS_FASTAUTO_MODE       4u

#ifndef XNU_UFS_GEAR
#define XNU_UFS_GEAR 1u
#endif

static uint32_t dme_get(uint32_t attr)
{
	uint32_t value = 0;

	return uic_cmd(UIC_DME_GET, attr << 16, 0, &value) == 0 ? value : 0;
}

static int dme_set(uint32_t attr, uint32_t value)
{
	return uic_cmd(UIC_DME_SET, attr << 16, value, 0) == 0;
}

/* The change itself: the DME_SET of PA_PWRMODE, then the local answer in IS and in HCS.UPMCRS. */
static int ufs_power_mode(uint32_t gear, uint32_t rx_lanes, uint32_t tx_lanes, uint32_t mode)
{
	static const uint32_t timeouts[6] = { 8191, 65535, 32767, 8191, 65535, 32767 };
	int ok;

	ok = dme_set(PA_RXGEAR, gear) && dme_set(PA_TXGEAR, gear) &&
	    dme_set(PA_ACTIVERXDATALANES, rx_lanes) && dme_set(PA_ACTIVETXDATALANES, tx_lanes) &&
	    dme_set(PA_RXTERMINATION, 1) && dme_set(PA_TXTERMINATION, 1) && dme_set(PA_HSSERIES, UFS_RATE_B);
	for (uint32_t i = 0; ok && i < 6; i++) {
		ok = dme_set(PA_PWRMODEUSERDATA0 + i, timeouts[i]);
	}
	ok = ok && dme_set(DME_LOCALFC0PROTECTION, timeouts[0]) && dme_set(DME_LOCALTC0REPLAY, timeouts[1]) &&
	    dme_set(DME_LOCALAFC0REQ, timeouts[2]);
	if (!ok) {
		dbg_puts("[ufs] attributes refused\n");
		return 0;
	}
	wr32(UFS_HC_BASE + 0x20, 1u << 4);
	if (uic_cmd(UIC_DME_SET, PA_PWRMODE << 16, mode << 4 | mode, 0) != 0) {
		dbg_puts("[ufs] PA_PWRMODE refused\n");
		return 0;
	}
	if (!ufs_wait(0x20, 1u << 4, 1u << 4, 1000)) {
		dbg_puts("[ufs] no answer to the power mode change\n");
		return 0;
	}
	wr32(UFS_HC_BASE + 0x20, 1u << 4);
	if (((rd32(UFS_HC_BASE + 0x30) >> 8) & 7) != 1) {
		dbg_puts("[ufs] power mode change refused, HCS=");
		dbg_hex(rd32(UFS_HC_BASE + 0x30), 8);
		dbg_puts("\n");
		return 0;
	}
	return 1;
}

/* mediatek,ufs-pmc-via-fastauto: HS-G1 rate B in FASTAUTO first, then the gear wanted, with no voltage touched. */
static int ufs_gear_up(uint32_t wanted)
{
	uint32_t rx = dme_get(PA_CONNECTEDRXDATALANES), tx = dme_get(PA_CONNECTEDTXDATALANES);
	uint32_t top = dme_get(PA_MAXRXHSGEAR), gear = mtkufs_pick_gear(top, wanted);

	dbg_puts("[ufs] link: rx lanes ");
	dbg_dec(rx);
	dbg_puts(", tx lanes ");
	dbg_dec(tx);
	dbg_puts(", max HS gear ");
	dbg_dec(top);
	dbg_puts(", asking for ");
	dbg_dec(gear);
	dbg_puts("\n");
	if (rx == 0 || tx == 0) {
		return 0;
	}
	dme_set(PA_TACTIVATE, 6);                        /* this phone's Samsung unit, as ufs-mediatek's quirk */
	if (!ufs_power_mode(1, rx, tx, UFS_FASTAUTO_MODE)) {
		return 0;
	}
	dbg_puts("[ufs] HS-G1B FASTAUTO\n");
	if (!dme_set(PA_TXHSADAPTTYPE, mtkufs_adapt(gear))) {
		dbg_puts("[ufs] PA_TXHSADAPTTYPE refused\n");
	}
	if (!ufs_power_mode(gear, rx, tx, UFS_FAST_MODE)) {
		return 0;
	}
	dbg_puts("[ufs] HS gear now rx ");
	dbg_dec(dme_get(PA_RXGEAR));
	dbg_puts(" tx ");
	dbg_dec(dme_get(PA_TXGEAR));
	dbg_puts("\n");
	return 1;
}

static uint64_t ufs_dest;

/* Each extent to its place in memory; then each extent's first block against the table, from memory. */
static int ufs_load(const uint8_t *table, int count)
{
	uint64_t started = dbg_ticks(), said = 0, loaded = 0;

	for (int i = 0; i < count; i++) {
		struct mtkufs_extent e = mtkufs_table_row(table, (uint32_t)i);
		uint64_t done = 0, at = 0;
		uint32_t lba = 0, blocks = 0;

		while (mtkufs_next_chunk(e.physical, e.length, ufs_part_first, UFS_CHUNK_BYTES, &done, &lba, &blocks)) {
			if (!ufs_read(lba, blocks, ufs_dest + e.logical + at)) {
				dbg_puts("[ufs] load stopped at extent ");
				dbg_dec((uint64_t)i);
				dbg_puts("\n");
				return 0;
			}
			at = done;
			loaded += (uint64_t)blocks * MTKUFS_BLOCK;
		}
		if (loaded - said >= 0x10000000ULL) {
			said = loaded;
			dbg_puts("[ufs] ");
			dbg_dec(loaded >> 20);
			dbg_puts(" MiB in ");
			dbg_dec((dbg_ticks() - started) * 1000 / watch_freq);
			dbg_puts(" ms\n");
		}
	}
	uint64_t ms = (dbg_ticks() - started) * 1000 / watch_freq;

	dbg_puts("[ufs] LOADED ");
	dbg_dec(loaded >> 20);
	dbg_puts(" MiB in ");
	dbg_dec(ms);
	dbg_puts(" ms: ");
	dbg_dec(ms ? (loaded >> 20) * 1000 / ms : 0);
	dbg_puts(" MiB/s\n");
	for (int i = 0; i < count; i++) {
		struct mtkufs_extent e = mtkufs_table_row(table, (uint32_t)i);

		if (mtkufs_crc32((const uint8_t *)(ufs_dest + e.logical), MTKUFS_BLOCK) != e.crc) {
			dbg_puts("[ufs] extent ");
			dbg_dec((uint64_t)i);
			dbg_puts(" came out wrong in memory\n");
			return 0;
		}
	}
	dbg_puts("[ufs] every extent checks in memory\n");
	return 1;
}

/* The whole job. 1 if every step held. Said a step at a time, so that a hang names itself. */
static int ufs_job(void)
{
	const uint8_t *table = (const uint8_t *)((uint64_t)_start + UFS_TABLE_OFFSET);
	int count = mtkufs_table_check(table, UFS_TABLE_ROOM);

	ufs_probe();
	if (!ufs_bringup() || !ufs_device_ready() || !ufs_find_userdata() || !ufs_gear_up(XNU_UFS_GEAR)) {
		return 0;
	}
	if (count < 0) {
		dbg_puts("[ufs] no extent table in this image\n");
		return 1;
	}
	dbg_puts("[ufs] table: ");
	dbg_dec((uint64_t)count);
	dbg_puts(" extents, ");
	dbg_dec(mtkufs_table_size(table));
	dbg_puts(" bytes\n");
	if (!ufs_check_extents(table, count, 3)) {
		return 0;
	}
	return ufs_dest ? ufs_load(table, count) : 1;
}

static uint64_t kv64(uint64_t va)
{
	return va ? *(const volatile uint64_t *)(va + XNU_SLIDE) : 0;
}

static uint32_t kv32(uint64_t va)
{
	return va ? *(const volatile uint32_t *)(va + XNU_SLIDE) : 0;
}

/* How far XNU has got, in the order arm_init does it. */
static int xnu_stage(void)
{
	if (kv64(ks.panic_str)) return 7;
	if (kv64(ks.initproc)) return 6;
	if (kv64(ks.kernel_map)) return 5;
	if (ks.vinfo && kv64(ks.vinfo + 16)) return 4; /* vinfo.v_baseaddr: initialize_screen ran */
	if (ks.uart_initted && (*(const volatile uint8_t *)(ks.uart_initted + XNU_SLIDE))) return 3;
	if (kv64(ks.first_avail)) return 2;     /* arm_vm_init */
	if (kv32(ks.pe_state)) return 1;        /* PE_state.initialized: PE_init_platform */
	return 0;
}

static void stage_text(int stage)
{
	dbg_puts(stage == 0 ? "0 nothing yet: before PE_init_platform" :
	    stage == 1 ? "1 PE_init_platform entered, before arm_vm_init" :
	    stage == 2 ? "2 arm_vm_init done, before serial_init" :
	    stage == 3 ? "3 serial_init done, before the video console" :
	    stage == 4 ? "4 video console up" :
	    stage == 5 ? "5 kernel VM up (kernel_bootstrap)" :
	    stage == 6 ? "6 init started" : "7 PANIC");
}

static void hb_puts(const char *s)
{
	while (*s) fbcon_putc(*s++);
}

static void hb_dec(uint64_t v)
{
	char b[24];
	int i = 0;

	do {
		b[i++] = (char)('0' + v % 10);
		v /= 10;
	} while (v);
	while (i) fbcon_putc(b[--i]);
}

/*
 * One line, always in the same place, on every turn of the watcher's loop. "turn" against "s" tells a
 * loop that stopped from a clock that did. (On the first run this line stayed at 0 s, stage 0, log 0
 * while the log itself kept arriving; why was not found. Hence the turn count and watch_freq.)
 */
static void heartbeat(uint64_t seconds, uint64_t turn, int stage, uint32_t log_len, int cached)
{
	uint32_t x = fbc.x, y = fbc.y, top = fbc.top;

	if (fbc.silent) {
		return;
	}
	fbc.top = 0;
	fbc.x = 0;
	fbc.y = DIAG_TOP;
	fb_rect(0, DIAG_TOP, PANEL_W, 16, 0xff003060u);
	fbc.bg = 0xff003060u;
	hb_puts(" watch ");
	hb_dec(seconds);
	hb_puts("s  turn ");
	hb_dec(turn);
	hb_puts("  stage ");
	hb_dec((uint64_t)stage);
	hb_puts("  log ");
	hb_dec(log_len);
	hb_puts(cached ? " B  live" : " B  ram only");
	fbc.bg = 0xff000000u;
	fbc.x = x;
	fbc.y = y;
	fbc.top = top;
}

#define WATCH_TURN_CHARS 512u

enum { UFS_JOB_RUNNING = 0, UFS_JOB_OK, UFS_JOB_FAILED };
static volatile uint32_t ufs_job_result;
static volatile uint32_t watcher_go;

static void dbg_dec_to_plog(uint64_t value)
{
	char text[24];
	int at = 23;

	text[at] = 0;
	do {
		text[--at] = (char)('0' + value % 10);
		value /= 10;
	} while (value);
	plog_puts(text + at);
}

#ifdef XNU_INPUT_PROBE
/* A byte over SPMI, bounded: -1 if the bus does not answer. Only reads. */
static int spmi_read8(uint32_t sid, uint32_t addr)
{
	uint64_t until = dbg_ticks() + watch_freq / 100;
	uint32_t status;

	do {
		status = rd32(MTK_PMIF_BASE + MTK_PMIF_SW_STA);
		if (mtk_spmi_fsm(status) == MTK_SPMI_FSM_WFVLDCLR) {
			wr32(MTK_PMIF_BASE + MTK_PMIF_SW_VLDCLR, 1);
		}
		if (dbg_ticks() > until) {
			return -1;
		}
	} while (mtk_spmi_fsm(status) != MTK_SPMI_FSM_IDLE);
	wr32(MTK_PMIF_BASE + MTK_PMIF_SW_ACC, mtk_spmi_read_word(sid, addr));
	do {
		status = rd32(MTK_PMIF_BASE + MTK_PMIF_SW_STA);
		if (dbg_ticks() > until || mtk_spmi_error(status)) {
			return -1;
		}
	} while (mtk_spmi_fsm(status) != MTK_SPMI_FSM_WFVLDCLR);
	int value = (int)(rd32(MTK_PMIF_BASE + MTK_PMIF_SW_RDATA) & 0xff);

	wr32(MTK_PMIF_BASE + MTK_PMIF_SW_VLDCLR, 1);
	return value;
}

#define KPD_BASE 0x1c00e000ULL

static void say_byte(const char *name, int value)
{
	plog_puts(name);
	plog_puts("=");
	if (value < 0) {
		plog_puts("none ");
		return;
	}
	dbg_hex((uint64_t)value, 2);
	plog_puts(" ");
}

static void input_probe_start(void)
{
	plog_puts("[input] ");
	say_byte("mt6363 id 8", spmi_read8(MTK_SPMI_SID_MT6363, 8));
	say_byte("9", spmi_read8(MTK_SPMI_SID_MT6363, 9));
	say_byte("mt6368 id 8", spmi_read8(MTK_SPMI_SID_MT6368, 8));
	say_byte("9", spmi_read8(MTK_SPMI_SID_MT6368, 9));
	say_byte("VTP en", spmi_read8(MTK_SPMI_SID_MT6368, 0x1c87));
	say_byte("VTP vsel", spmi_read8(MTK_SPMI_SID_MT6368, 0x1da5));
	plog_puts("\n");
}

/* Every change of the key registers, with the time: someone is pressing the buttons. */
static void input_probe_turn(uint64_t seconds)
{
	static int last_top = -2;
	static uint32_t last_kp[6];
	int top = spmi_read8(MTK_SPMI_SID_MT6363, 0x1e);
	int changed = top != last_top;
	uint32_t kp[6];

	for (uint32_t i = 0; i < 6; i++) {
		kp[i] = rd32(KPD_BASE + i * 4);
		changed |= kp[i] != last_kp[i];
		last_kp[i] = kp[i];
	}
	if (!changed) {
		return;
	}
	last_top = top;
	plog_puts("[input ");
	dbg_dec_to_plog(seconds);
	plog_puts("s] ");
	say_byte("top1e", top);
	plog_puts("kp");
	for (uint32_t i = 0; i < 6; i++) {
		plog_puts(" ");
		dbg_hex(kp[i], 4);
	}
	plog_puts("\n");
}
#endif

#define THUMB_COLS 40u
#define THUMB_ROWS 44u

static uint32_t thumb_said;

/* The panel as letters, in the log, when it has changed: nobody may be looking at the phone. */
static void fb_thumbnail(uint64_t seconds)
{
	uint32_t sum = 2166136261u;

	for (uint32_t pass = 0; pass < 2; pass++) {
		if (pass) {
			if (sum == thumb_said) {
				return;
			}
			thumb_said = sum;
			dbg_puts("[screen at ");
			dbg_dec(seconds);
			dbg_puts(" s]\n");
		}
		for (uint32_t row = 0; row < THUMB_ROWS; row++) {
			for (uint32_t col = 0; col < THUMB_COLS; col++) {
				uint64_t at = fbc.base + (uint64_t)((row * 2 + 1) * XNU_SCREEN_ROWS / (THUMB_ROWS * 2)) * LK_FB_PITCH +
				    (uint64_t)((col * 2 + 1) * PANEL_W / (THUMB_COLS * 2)) * 4;
				char c = log_thumb_char(rd32(at));

				if (pass) {
					dbg_putc(c);
				} else {
					sum = (sum ^ (uint8_t)c) * 16777619u;
				}
			}
			if (pass) {
				dbg_putc('\n');
			}
		}
	}
}

#define CAPTURE_STEP 8u
#ifndef XNU_CAPTURE_S
#define XNU_CAPTURE_S 0u
#endif

/* The panel itself, in the log, once: tools/duchamp_frame.py makes a picture of it. Not on the screen's own strip. */
static void fb_capture(uint64_t seconds)
{
	plog_puts("\n[frame ");
	dbg_dec_to_plog(PANEL_W / CAPTURE_STEP);
	plog_puts(" ");
	dbg_dec_to_plog(XNU_SCREEN_ROWS / CAPTURE_STEP);
	plog_puts(" at ");
	dbg_dec_to_plog(seconds);
	plog_puts(" s]\n");
	for (uint32_t row = 0; row < XNU_SCREEN_ROWS / CAPTURE_STEP; row++) {
		for (uint32_t col = 0; col < PANEL_W / CAPTURE_STEP; col++) {
			char hex[3];

			log_pixel_hex(rd32(fbc.base + (uint64_t)(row * CAPTURE_STEP) * LK_FB_PITCH + (uint64_t)(col * CAPTURE_STEP) * 4), hex);
			plog_putc(hex[0]);
			plog_putc(hex[1]);
			plog_putc(hex[2]);
		}
		plog_putc('\n');
	}
	plog_puts("[frame end]\n");
}

void watcher_main(void)
{
	/*
	 * TCR_EL1 means nothing at EL2, and the map only knows a framebuffer in the last GiB below 4 GiB:
	 * otherwise this stays uncached, and only what XNU has written back (its log) can be read.
	 */
	int cached = current_el() == 1 && fbc.base >= 0xc0000000ULL && fbc.base < 0x100000000ULL;
	uint64_t started = dbg_ticks(), turn = 0;
	uint32_t seen = 0;
	int captured = XNU_CAPTURE_S == 0;
#ifdef XNU_INPUT_PROBE
	int probing = 0;
#endif
	int stage = -1;

#ifdef XNU_UFS_BRINGUP
	/* Everything uncached yet: see ufs_read's comment. The boot core is waiting, silent, and keeps the time. */
	ufs_job_result = ufs_job() ? UFS_JOB_OK : UFS_JOB_FAILED;
	while (!watcher_go) {
		__asm__ volatile("yield");
	}
#ifdef XNU_ALL_CORES
	watcher_up = 1;
	psci_cpu_off();
#endif
#endif
	if (cached) {
		watcher_map();
		mmu_on((uint64_t)watch_l1);
	}
	watcher_up = 1;
	dcache_clean_range((uint64_t)&watcher_up, (uint64_t)&watcher_up + 8);

#ifdef XNU_FULL_SCREEN
	fbc.silent = 1;
#endif
	fbc.scale = 1;
	fbc.fg = 0xff40ff40u;
	fbc.bg = 0xff000000u;
	fbc.top = DIAG_TOP + 16;
	fbc.x = 0;
	fbc.y = fbc.top;
	dbg_puts("[watch] up on cpu 0x");
	dbg_hex(rsr("mpidr_el1"), 8);
	dbg_puts(" EL");
	dbg_dec(current_el());
	dbg_puts(cached ? ", reading XNU live" : ", reading RAM only");
	dbg_puts(", cntfrq ");
	dbg_dec(dbg_freq());
	dbg_puts(" (boot core ");
	dbg_dec(watch_freq);
	dbg_puts(")\n");
#ifndef XNU_UFS_BRINGUP
	if (cached) {
		ufs_probe();
	}
#endif

	for (;;) {
		uint32_t len, take = 0;

		dcache_clean_range((uint64_t)&watcher_stop, (uint64_t)&watcher_stop + 8);
		if (watcher_stop) {
			/* The main core uses fbc next, uncached: nothing of ours may land on top of it later. */
			dcache_clean_range((uint64_t)&fbc, (uint64_t)&fbc + sizeof(fbc));
			halt();
		}
		len = kv32(ks.log_len);
		if (len <= 0x180000 && ks.log) {
			/* A piece at a time: the line below, and the stop flag above, must keep their turn. */
			take = watch_chunk(seen, len, WATCH_TURN_CHARS);
			for (uint32_t i = 0; i < take; i++) {
				int c = log_screen_char(*(const volatile char *)(ks.log + XNU_SLIDE + seen + i));

				if (c) dbg_putc((char)c);
			}
			seen += take;
		}
		if (cached) {
			int now = xnu_stage();

			if (now != stage) {
				stage = now;
				dbg_puts("[watch ");
				dbg_dec((dbg_ticks() - started) / watch_freq);
				dbg_puts("s] stage ");
				stage_text(stage);
				dbg_puts("\n");
			}
		}
		heartbeat((dbg_ticks() - started) / watch_freq, ++turn, stage, len, cached);
#ifdef XNU_INPUT_PROBE
		if (cached) {
			if (!probing) {
				probing = 1;
				input_probe_start();
			}
			input_probe_turn((dbg_ticks() - started) / watch_freq);
		}
#endif
#ifdef XNU_UFS_BRINGUP
		if (cached && !captured && (dbg_ticks() - started) / watch_freq >= XNU_CAPTURE_S) {
			captured = 1;
			fb_capture((dbg_ticks() - started) / watch_freq);
		}
		if (cached && (turn & 0xff) == 0) {
			fb_thumbnail((dbg_ticks() - started) / watch_freq);
			dbg_puts("[watch ");
			dbg_dec((dbg_ticks() - started) / watch_freq);
			dbg_puts("s] log ");
			dbg_dec(len);
			dbg_puts(" B\n");
		}
#endif
		if (XNU_RUN_LIMIT_S != 0 && can_reset && (dbg_ticks() - started) / watch_freq >= XNU_RUN_LIMIT_S) {
			dbg_puts("\n=== run limit reached: stage ");
			dbg_dec((uint64_t)stage);
			dbg_puts(", XNU did not end by itself ===\n");
			reset_to_recovery();
		}
		if (take < WATCH_TURN_CHARS) {
			/* caught up: wait for more, by the boot core's clock */
			/* WFE alone has no deadline when the guest is idle or stuck and sends no SEV.
			 * Arm Generic Timer event stream bounds sleep on the reserved EL1 watcher core.
			 * Bit15 at 13MHz generates ~198 events/s; preserve all unrelated timer controls.
			 */
			if (current_el() == 1) {
				uint64_t ctl = rsr("CNTKCTL_EL1");
				ctl = (ctl & ~0x200fcULL) | 0xf4ULL; /* EVNTIS=0, EVNTI=15, DIR=0, EN=1 */
				wsr("CNTKCTL_EL1", ctl);
				__asm__ volatile("isb");
			}
			uint64_t until = dbg_ticks() + watch_freq / 10;

			while (dbg_ticks() < until) {
				/* Same sleeping wait validated in gpu163+; do not spin a core. */
				__asm__ volatile("wfe");
			}
		}
	}
}

static int64_t watcher_cpu_on_result;

static void watcher_cpu_on(void)
{
#if LOADER_WATCH
	watch_freq = dbg_freq();
	watcher_cpu_on_result = psci_cpu_on(WATCH_MPIDR, (uint64_t)&watcher_entry, 0);
#endif
}

#ifdef XNU_UFS_BRINGUP
#define UFS_JOB_LIMIT_S 90u

/* The other core does it, so that a hung bus leaves this one able to end the run. */
static void ufs_job_wait(void)
{
	uint64_t until = dbg_ticks() + dbg_freq() * UFS_JOB_LIMIT_S;

	while (ufs_job_result == UFS_JOB_RUNNING && dbg_ticks() < until) {
		__asm__ volatile("yield");
	}
	if (ufs_job_result == UFS_JOB_OK) {
		dbg_puts("[ufs] job done\n");
		return;
	}
	dbg_puts(ufs_job_result == UFS_JOB_RUNNING ? "[ufs] job hung: ending the run\n" : "[ufs] job failed: ending the run\n");
	if (can_reset) {
		reset_to_recovery();
	}
	halt();
}
#endif

static void watcher_start(void)
{
#if LOADER_WATCH
	int64_t r = watcher_cpu_on_result;

	watcher_go = 1;
	for (int i = 0; i < 50 && !watcher_up; i++) {
		dbg_delay_ms(10);
	}
	if (!watcher_up) {
		/* Worth saying, and not worth stopping for: XNU runs the same without it. */
		fbc.top = 0;
		fbc.scale = 2;
		fbc.x = 0;
		fbc.y = DIAG_TOP;
		dbg_puts("watcher not seen: PSCI CPU_ON returned ");
		if (r < 0) {
			dbg_putc('-');
			r = -r;
		}
		dbg_dec((uint64_t)r);
		dbg_puts("\n");
	}
#endif
}

/* ---- main ---- */

static void cmdline_text(char *line, const char *text)
{
	while (*line) {
		line++;
	}
	while (*text) {
		*line++ = *text++;
	}
	*line = 0;
}

static void cmdline_add(char *line, const char *name, uint64_t value, uint32_t base)
{
	char digits[24];
	int count = 0;

	while (*line) {
		line++;
	}
	while (*name) {
		*line++ = *name++;
	}
	do {
		uint32_t digit = (uint32_t)(value % base);

		digits[count++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
		value /= base;
	} while (value);
	while (count) {
		*line++ = digits[--count];
	}
	*line = 0;
}

extern char chain_stub[], chain_stub_end[];

#define CHAIN_STUB_PA          0x47000000ULL  /* free RAM behind the blob, below LK's device tree */
#define ANDROID_KERNEL_PA      0x40000000ULL  /* vendor_boot's kernel_addr; Image's text_offset is 0 */

/* Android's kernel, as if LK had started it: nothing has been touched yet. */
static void __attribute__((noreturn)) chain_android(uint64_t dtb, uint64_t field)
{
	volatile uint32_t *to = (volatile uint32_t *)CHAIN_STUB_PA;
	const volatile uint32_t *from = (const volatile uint32_t *)chain_stub;
	uint64_t bytes = (chain_image_size(field) + 7ULL) & ~7ULL;
	void (*stub)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) = (void (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t))CHAIN_STUB_PA;

	for (uint64_t i = 0; i < (uint64_t)(chain_stub_end - chain_stub) / 4; i++) {
		to[i] = from[i];
	}
	__asm__ volatile("dsb sy; ic iallu; dsb sy; isb" ::: "memory");
	stub(dtb, ANDROID_KERNEL_PA, (uint64_t)_start + chain_image_offset(field), bytes, ANDROID_KERNEL_PA);
	__builtin_unreachable();
}

void duchamp_main(uint64_t dtb)
{
	uint64_t fb_from_lk;
	uint64_t chain = *(const volatile uint64_t *)((uint64_t)_start + IMAGE_RES2_OFFSET);

	/* An image with no kernel behind it (or a corrupt field) runs XNU, as it always did. */
	if (chain_image_size(chain) != 0 &&
	    *(const volatile uint32_t *)((uint64_t)_start + chain_image_offset(chain) + 0x38) == 0x644d5241u) {
#ifdef XNU_HW_WATCHDOG
		if (run_never_came_back(*RUN_MARK)) {
			run_mark_set(0);
			chain_android(dtb, chain);      /* the last run hung or was reset by hand: OrangeFox, not XNU again */
		}
#endif
		if (!boot_wants_xnu(lk_boot_mode(dtb))) {
			chain_android(dtb, chain);
		}
		can_reset = 1;
	}

	wdt_disable();
	plog_resume();

	fb_from_lk = videolfb_base(dtb);
	fbcon_init(fb_from_lk ? fb_from_lk : LK_FB_BASE, LK_FB_PITCH, 1, 1);
	fbc.scale = 2;

	/* Draw solid verification banner */
	fb_rect(0, 0, PANEL_W, 56, 0xff00aa44u);    /* Solid Green bar */
	fb_rect(0, 60, PANEL_W, 56, 0xff0066ccu);   /* Solid Blue bar */

	fbc.x = 16;
	fbc.y = 130;
	fbc.fg = 0xffffffffu;
	fbc.bg = 0xff000000u;

#ifdef XNU_SHOW_RESET_REASON
	/* For a photo: what the chip and LK say about the last reset, big, for 8 s. Only reads. */
	{
		uint32_t length = 0;
		const char *args = (const char *)fdt_prop(dtb, "bootargs", &length);

		fbc.scale = 4;
		fbc.x = 16;
		fbc.y = 140;
		dbg_puts("RESET REASON\n");
		for (uint32_t reg = 0; reg <= 0x30; reg += 4) {
			dbg_puts("TOPRGU+");
			dbg_hex(reg, 2);
			dbg_puts("=");
			dbg_hex(rd32(0x1c00a000ULL + reg), 8);
			dbg_puts("\n");
		}
		for (uint32_t i = 0; args && i + 9 < length; i++) {
			if (args[i] == 'r' && args[i + 1] == 'e' && args[i + 2] == 'a' && args[i + 3] == 's' && args[i + 4] == 'o' && args[i + 5] == 'n' && args[i + 6] == '=') {
				uint32_t k = i;

				while (k > 0 && args[k - 1] != ' ') {
					k--;
				}
				while (k < length && args[k] && args[k] != ' ') {
					dbg_putc(args[k++]);
				}
				dbg_puts("\n");
			}
		}
		dbg_puts("MARK=");
		dbg_hex(*RUN_MARK, 16);
		dbg_puts("\n");
		dbg_delay_ms(8000);
		fbc.scale = 2;
	}
#endif
	dbg_puts("====================================================\n");
	dbg_puts(" HakiOS Darwin / XNU Bare-Metal Bootloader\n");
	dbg_puts(" Target: Xiaomi POCO X6 Pro 5G (duchamp / MT6897)\n");
	dbg_puts(" SoC: MediaTek Dimensity 8300 Ultra\n");
	dbg_puts("====================================================\n\n");

	dbg_puts("LK: dtb 0x");
	dbg_hex(dtb, 10);
	dbg_puts(" framebuffer 0x");
	dbg_hex(fb_from_lk, 10);
	dbg_puts(fb_from_lk == LK_FB_BASE ? " (as expected)\n" : " (NOT the expected one!)\n");
	dbg_puts("  EL=");
	dbg_dec(current_el());
	dbg_puts(" SCTLR=0x");
	dbg_hex(sctlr_cur(), 8);
	dbg_puts(" MPIDR=0x");
	dbg_hex(rsr("mpidr_el1"), 8);
	dbg_puts(" MIDR=0x");
	dbg_hex(rsr("midr_el1"), 8);
	dbg_puts("\n  CNTFRQ=");
	dbg_dec(dbg_freq());
	dbg_puts(" CNTPCT-CNTVCT=0x");
	dbg_hex(rsr("cntpct_el0") - rsr("cntvct_el0"), 16);
	dbg_puts("\n");

	/* identity.h holds pointers: right only at the address this was linked for. */
	if ((uint64_t)_start != LINK_ADDRESS) {
		dbg_puts("FATAL: loaded at 0x");
		dbg_hex((uint64_t)_start, 10);
		dbg_puts(", linked for 0x40000000\n[HALT] Hold Power + Vol Down for fastboot.\n");
		halt();
	}

	const uint8_t *kernel_raw = (const uint8_t *)((uint64_t)_start + KERNEL_PAYLOAD_OFFSET);
	const struct mach_header_64 *mh = (const struct mach_header_64 *)kernel_raw;

	if (mh->magic != XNU_MH_MAGIC_64) {
		dbg_puts("FATAL: No Mach-O kernel found at offset 0x100000! Magic=0x");
		dbg_hex(mh->magic, 8);
		dbg_puts("\n[HALT] Hold Power + Vol Down for fastboot.\n");
		halt();
	}

	dbg_puts("[1/5] Unpacking Mach-O kernel segments to DDR...\n");
	uint64_t top_of_kernel = XNU_PHYS_BASE + 0x03000000ULL;
	uint64_t entry_va = xnu_entry_va(kernel_raw);

	const uint8_t *cmd_ptr = (const uint8_t *)(mh + 1);
	for (uint32_t i = 0; i < mh->ncmds; i++) {
		const struct load_command *lc = (const struct load_command *)cmd_ptr;
		if (lc->cmd == XNU_LC_SEGMENT_64) {
			const struct segment_command_64 *seg = (const struct segment_command_64 *)lc;
			if (seg->vmsize > 0 && seg->vmaddr >= XNU_VIRT_BASE) {
				uint64_t seg_pa = XNU_PHYS_BASE + (seg->vmaddr - XNU_VIRT_BASE);

				if (seg->filesize > 0) {
					memcpy((void *)seg_pa, kernel_raw + seg->fileoff, seg->filesize);
				}
				if (seg->vmsize > seg->filesize) {
					memset((void *)(seg_pa + seg->filesize), 0, seg->vmsize - seg->filesize);
				}
				uint64_t seg_end = seg_pa + seg->vmsize;
				if (seg_end > top_of_kernel) top_of_kernel = seg_end;
			}
		}
		cmd_ptr += lc->cmdsize;
	}
	if (!entry_va) {
		dbg_puts("FATAL: the kernel has no LC_UNIXTHREAD\n[HALT] Hold Power + Vol Down for fastboot.\n");
		halt();
	}
	uint64_t entry_pa = entry_va + XNU_SLIDE;
	dbg_puts("  kernel end 0x");
	dbg_hex(top_of_kernel, 10);
	dbg_puts(", entry 0x");
	dbg_hex(entry_pa, 10);
	dbg_puts("\n");

	dbg_puts("[2/5] Patching the kernel for this phone...\n");
	xnu_find_syms(kernel_raw, &ks);
	uint32_t patched = xnu_patch_kernel(&ks, XNU_SLIDE);
	dbg_puts(patched & PATCH_UART_QUIET ? "  PL011 console: silenced, kprintf goes to loader_log\n" :
	    "  PL011 console: symbols missing, leaving out /arm-io/uart0\n");
	dbg_puts(patched & PATCH_VC_COLORS ? "  console colours: opaque\n" : "  console colours: symbol missing\n");
	dbg_puts(patched & PATCH_GIC_EOI ? "  gic_v3_irq_cpu_init: clears EOImode\n" :
	    "  gic_v3_irq_cpu_init: BPR1 write not found\n");

	volatile uint64_t *slot = ks.stub_slot ? (volatile uint64_t *)(ks.stub_slot + XNU_SLIDE) : (volatile uint64_t *)0;
	if (slot && slot[0] == 0x545352444C554E58ULL) { /* "XNULDRST" */
		slot[1] = (uint64_t)&loader_return_entry;
		slot[2] = XNU_CHECKPOINT;
		slot[3] = XNU_SLIDE;
		dbg_puts("  return stub set, checkpoint ");
		dbg_dec(XNU_CHECKPOINT);
		dbg_puts("\n");
	} else {
		dbg_puts("  WARNING: XNU return slot not found!\n");
	}

	/*
	 * Ramdisk, device tree and boot_args, in that order, all below topOfKernelData. XNU hands
	 * everything above it to the page allocator (arm_vm_init: avail_start), so a ramdisk up there
	 * would be overwritten by the first pages it gives out. As mtkloader.c does it.
	 */
	dbg_puts("[3/5] Placing the ramdisks...\n");
	uint64_t rd_size = *(const volatile uint64_t *)((uint64_t)_start + IMAGE_RES3_OFFSET);
	uint64_t rd1_size = *(const volatile uint64_t *)((uint64_t)_start + IMAGE_RES4_OFFSET);
	if (!rd_size) {
		rd_size = RAMDISK_DEFAULT_SIZE;
	}
	/* With an extent table the first disk is the file on userdata, not what is in the image. */
	uint64_t disk0_size = rd_size;
#ifdef XNU_UFS_BRINGUP
	const uint8_t *ufs_table = (const uint8_t *)((uint64_t)_start + UFS_TABLE_OFFSET);

#ifndef XNU_UFS_ROOT
	if (mtkufs_table_check(ufs_table, UFS_TABLE_ROOM) > 0) {
		disk0_size = mtkufs_table_size(ufs_table);
	}
#endif
#endif
	struct rd_layout disks = layout_ramdisks(top_of_kernel, disk0_size, rd1_size);

	if (disk0_size == rd_size) {
		memcpy((void *)disks.rd0_pa, (const void *)((uint64_t)_start + RAMDISK_PAYLOAD_OFFSET), rd_size);
	}
#ifdef XNU_UFS_BRINGUP
	else {
		ufs_dest = disks.rd0_pa;
	}
	watcher_cpu_on();
	ufs_job_wait();
#endif
	dbg_puts("  md0 at 0x");
	dbg_hex(disks.rd0_pa, 10);
	dbg_puts(", ");
	dbg_dec(disk0_size);
	dbg_puts(" bytes\n");
	if (rd1_size) {
		memcpy((void *)disks.rd1_pa, (const void *)((uint64_t)_start + RAMDISK_PAYLOAD_OFFSET + layout_align(rd_size)), rd1_size);
		dbg_puts("  md1 at 0x");
		dbg_hex(disks.rd1_pa, 10);
		dbg_puts(", ");
		dbg_dec(rd1_size);
		dbg_puts(" bytes\n");
	}

	dbg_puts("[4/5] Building the device tree and boot_args...\n");
	uint64_t dt_pa = disks.after;
	struct adt_params params = {
		.rd_pa = disks.rd0_pa,
		.rd_size = disk0_size,
		.rd1_pa = disks.rd1_pa,
		.rd1_size = rd1_size,
		.cntfrq = dbg_freq(),
		.seed_mix = dbg_ticks(),
		.uart0 = (patched & PATCH_UART_QUIET) != 0,
	};
	uint32_t dt_len = build_adt((uint8_t *)dt_pa, &params);
	if (!dt_len) {
		dbg_puts("FATAL: the device tree did not fit\n[HALT] Hold Power + Vol Down for fastboot.\n");
		halt();
	}

	uint64_t ba_pa = (dt_pa + dt_len + PAGE_16K - 1) & ~(PAGE_16K - 1);
	/* The data volume's table, if this image carries one: below topOfKernelData, so nobody takes its pages. */
	const volatile uint32_t *var_record = (const volatile uint32_t *)((uint64_t)_start + VAR_TABLE_RECORD);
	uint32_t var_room = var_record[0] == VAR_TABLE_MAGIC ? var_record[1] : 0;
	const uint8_t *var_table = (const uint8_t *)((uint64_t)_start + *(const volatile uint64_t *)((uint64_t)_start + VAR_TABLE_RECORD + 8));
	int var_rows = XNU_UFS_ON && var_room ? mtkufs_table_check(var_table, var_room) : -1;
	uint64_t var_table_size = var_rows > 0 ? MTKUFS_TABLE_HEAD + (uint64_t)var_rows * MTKUFS_TABLE_ROW : 0;
	uint64_t var_table_pa = ba_pa + PAGE_16K;
	uint64_t sys_table_pa = var_table_pa + layout_align(var_table_size);
	uint64_t sys_table_size = 0;
#ifdef XNU_UFS_ROOT
	/* An installed system: the kernel reads the image off userdata as it needs it, by this table. Nothing of it in memory. */
	int sys_rows = mtkufs_table_check((const uint8_t *)((uint64_t)_start + UFS_TABLE_OFFSET), UFS_TABLE_ROOM);

	if (sys_rows <= 0) {
		dbg_puts("FATAL: this image has no table of the system image\n");
		reset_to_recovery();
	}
	sys_table_size = MTKUFS_TABLE_HEAD + (uint64_t)sys_rows * MTKUFS_TABLE_ROW;
	memcpy((void *)sys_table_pa, (const void *)((uint64_t)_start + UFS_TABLE_OFFSET), sys_table_size);
#endif
	uint64_t top = sys_table_pa + layout_align(sys_table_size);

	if (var_table_size) {
		memcpy((void *)var_table_pa, var_table, var_table_size);
	}
	struct boot_args *ba = (struct boot_args *)ba_pa;

	if (top >= PANIC_LOG_BASE) {
		dbg_puts("FATAL: no memory left behind the kernel\n[HALT] Hold Power + Vol Down for fastboot.\n");
		halt();
	}
#ifdef XNU_RAM_HOLE_PA
	/* XNU takes what is below topOfKernelData as it is, mapped: the reserved 8 KiB must be above it */
	if (top >= XNU_RAM_HOLE_PA) {
		dbg_puts("FATAL: the kernel and its disks reach the reserved hole\n[HALT] Hold Power + Vol Down for fastboot.\n");
		halt();
	}
#endif
	memset(ba, 0, sizeof(*ba));
	ba->revision = 2;
	ba->version = 2;
	ba->virtBase = XNU_VIRT_BASE;
	ba->physBase = XNU_PHYS_BASE;
	ba->memSize = XNU_DRAM_SIZE;
	ba->memSizeActual = XNU_DRAM_SIZE;
	ba->topOfKernelData = top;

	uint32_t fb_skip = fb_rows_to_16k(fbc.base, LK_FB_PITCH);

	/* bit 0: a physical address, initialize_screen maps it */
	ba->video.v_baseAddr = (fbc.base + (uint64_t)fb_skip * LK_FB_PITCH) | 1ULL;
	ba->video.v_display = 0;                /* 0: the kernel's text console */
	ba->video.v_rowBytes = LK_FB_PITCH;
	ba->video.v_width = PANEL_W;
	/* The bottom of the panel stays the watcher's: XNU's console neither draws nor scrolls there. */
	ba->video.v_height = XNU_SCREEN_ROWS - fb_skip;
	ba->video.v_depth = 32 | (1 << 16);     /* 32bpp, scale 2x (font 16x32 for high-DPI AMOLED) */

	/* A virtual address: XNU reads it with the MMU on. x0 alone stays physical. */
	ba->deviceTreeP = dt_pa - XNU_SLIDE;
	ba->deviceTreeLength = dt_len;

	_Static_assert(sizeof(XNU_BOOT_ARGS) + 180 <= BOOT_LINE_LENGTH, "command line too long");
	memcpy(ba->commandLine, XNU_BOOT_ARGS, sizeof(XNU_BOOT_ARGS));
	/* Where XNU's screen starts on the panel: the touch screen counts from the panel's edge. */
	cmdline_add(ba->commandLine, " fbskip=", fb_skip, 10);
#ifdef XNU_RAM_HOLE_PA
	cmdline_add(ba->commandLine, " ram_hole=0x", XNU_RAM_HOLE_PA, 16);
	cmdline_add(ba->commandLine, " ram_hole_size=0x", XNU_RAM_HOLE_SIZE, 16);
#endif
#ifdef XNU_UFS_BRINGUP
	if (var_table_size) {
		cmdline_add(ba->commandLine, " ufsvar_pa=0x", var_table_pa, 16);
		cmdline_add(ba->commandLine, " ufsvar_len=", var_table_size, 10);
		cmdline_add(ba->commandLine, " ufs_first=", ufs_part_first, 10);
		cmdline_text(ba->commandLine, " var_hfs=ufsvar");
	}
#ifdef XNU_UFS_ROOT
	cmdline_add(ba->commandLine, " ufssys_pa=0x", sys_table_pa, 16);
	cmdline_add(ba->commandLine, " ufssys_len=", sys_table_size, 10);
	cmdline_text(ba->commandLine, " ufs_root=1");
	if (!var_table_size) {
		cmdline_add(ba->commandLine, " ufs_first=", ufs_part_first, 10);
	}
#endif
#endif

	dbg_puts("  device tree 0x");
	dbg_hex(dt_pa, 10);
	dbg_puts(", ");
	dbg_dec(dt_len);
	dbg_puts(" bytes; boot_args 0x");
	dbg_hex(ba_pa, 10);
	dbg_puts(", top 0x");
	dbg_hex(top, 10);
	dbg_puts("\n  cmdline: ");
	dbg_puts(ba->commandLine);
	dbg_puts("\n");

	dbg_puts("[5/5] Handoff...\n");
	/* The first disk came by DMA, past every cache. No line of it was ever written from here. */
	dcache_clean_range(XNU_PHYS_BASE, disks.rd0_pa);
	dcache_clean_range(disks.rd0_pa + layout_align(disk0_size), top);
	gic_fix_eoimode();

	dbg_puts("\n>>> JUMPING TO XNU (0x");
	dbg_hex(entry_pa, 10);
	dbg_puts(") in 2 s <<<\n");
	dbg_delay_ms(2000);

	/*
	 * Black, with a thin cyan line. The line says only that the LOADER got this far: nothing about
	 * XNU. XNU's console clears it when it comes up, so a line still there means no console yet.
	 */
	fb_rect(0, 0, PANEL_W, PANEL_H, 0xff000000u);
#ifndef XNU_FULL_SCREEN
	fb_rect(0, 0, PANEL_W, 8, 0xff00ffffu);
#endif

#ifndef XNU_UFS_BRINGUP
	watcher_cpu_on();
#endif
	watcher_start();
#ifdef XNU_HW_WATCHDOG
	run_mark_set(RUN_MARK_RUNNING);
	/*
	 * Instead of a watching core: a reset of the chip's own if the kernel stops feeding it (hakios.mtkwdt.c, mtk_wdt=1). Recovery is
	 * marked first, in a register that survives that reset, so a hung kernel comes back as OrangeFox and never boots XNU again.
	 */
	wr32(TOPRGU_REBOOT_MODE, reboot_mode_recovery(rd32(TOPRGU_REBOOT_MODE)));
	wdt_arm(XNU_HW_WATCHDOG);
#endif
	jump_to_xnu(entry_pa, ba_pa);
}
