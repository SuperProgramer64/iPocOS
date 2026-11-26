/*
 * duchamp_diag.c: Bare-metal bringup & display probe for POCO X6 Pro (duchamp, MT6897)
 *
 * Runs with MMU/caches off when Little Kernel (LK) starts the kernel image.
 *
 * - Paints test bars on LK's 1220x2712 framebuffer (0xfcc2f000).
 * - Writes register & system status to ramoops console (0x4812f000).
 * - Probes GICv3 (Distributor 0x0c400000, Redistributors 0x0c440000).
 * - Probes UFS 4.1 controller (0x112b0000).
 * - Chains to Android kernel at CHAIN_OFFSET (0x40000), or reboots to OrangeFox.
 */
#include <stdint.h>
#include "mtkdbg.h"

#define CHAIN_OFFSET  0x40000u
#define KERNEL_PA     0x40000000ULL
#define STUB_PA       0x4a000000ULL

/* GICv3 registers */
#define GICD_BASE     0x0c400000ULL
#define GICR_BASE     0x0c440000ULL
#define GICD_CTLR     (GICD_BASE + 0x0000)
#define GICD_TYPER    (GICD_BASE + 0x0004)
#define GICD_IIDR     (GICD_BASE + 0x0008)

/* UFS 4.1 host controller registers */
#define UFSHCI_BASE   0x112b0000ULL
#define UFS_CAP       (UFSHCI_BASE + 0x00)
#define UFS_VER       (UFSHCI_BASE + 0x04)
#define UFS_HCS       (UFSHCI_BASE + 0x30)
#define UFS_IS        (UFSHCI_BASE + 0x20)

extern char _start[];
extern char chain_stub[], chain_stub_end[];
static uint64_t chain_dtb;

static void __attribute__((noreturn))
chain_android(void)
{
	const volatile uint32_t *img = (const volatile uint32_t *)((uint64_t)_start + CHAIN_OFFSET);
	uint64_t image_size;

	if (img[14] != 0x644d5241u) { /* "ARM\x64" */
		dbg_puts("duchamp_diag: no Android Image at CHAIN_OFFSET; rebooting to OrangeFox\n");
		dbg_delay_ms(2000);
		wdt_reboot_recovery();
	}

	const volatile uint32_t *hdr = (const volatile uint32_t *)_start;
	image_size = ((uint64_t)hdr[11] << 32 | hdr[10]);
	image_size = (image_size + 7) & ~7ULL;
	dbg_puts("duchamp_diag: chaining to Android Image (");
	dbg_dec(image_size);
	dbg_puts(" bytes)...\n");

	volatile uint32_t *dst = (volatile uint32_t *)STUB_PA;
	const volatile uint32_t *src = (const volatile uint32_t *)chain_stub;
	for (uint64_t i = 0; i < (uint64_t)(chain_stub_end - chain_stub) / 4; i++) {
		dst[i] = src[i];
	}
	__asm__ volatile("dsb sy; ic iallu; dsb sy; isb" ::: "memory");
	void (*stub)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) = (void *)STUB_PA;
	stub(chain_dtb, KERNEL_PA, (uint64_t)img, image_size, KERNEL_PA);
	__builtin_unreachable();
}

void
fbdiag_fault(uint64_t vec, uint64_t esr, uint64_t elr, uint64_t far)
{
	fbc.fg = 0xffff4040u;
	dbg_puts("\nduchamp_diag: FAULT vec=");
	dbg_hex(vec, 3);
	dbg_puts(" ESR=");
	dbg_hex(esr, 8);
	dbg_puts(" ELR=");
	dbg_hex(elr, 10);
	dbg_puts(" FAR=");
	dbg_hex(far, 10);
	dbg_puts("\nRebooting to OrangeFox in 3 seconds...\n");
	dbg_delay_ms(3000);
	wdt_reboot_recovery();
}

static void
bar(uint32_t y, uint32_t color, const char *label)
{
	fb_rect(0, y, PANEL_W, 64, color);
	uint32_t saved_y = fbc.y, saved_x = fbc.x, saved_bg = fbc.bg, saved_fg = fbc.fg;

	fbc.x = 16;
	fbc.y = y + 16;
	fbc.bg = 0xff000000u;
	fbc.fg = 0xffffffffu;
	while (*label) {
		fbcon_putc(*label++);
	}
	fbc.x = saved_x;
	fbc.y = saved_y;
	fbc.bg = saved_bg;
	fbc.fg = saved_fg;
}

void
duchamp_main(uint64_t dtb)
{
	chain_dtb = dtb;
	wdt_disable();
	plog_reset();

	/* Initialize framebuffer console at LK_FB_BASE (0xfcc2f000) */
	fbcon_init(LK_FB_BASE, LK_FB_PITCH, 1, 1);
	fbc.scale = 2;

	/* Draw splash test bars */
	bar(0,   0xffff0000u, "POCO X6 Pro (duchamp) - XNU Bringup");
	bar(72,  0xff00ff00u, "MediaTek Dimensity 8300 (MT6897) - ARMv9");
	bar(144, 0xff0088ffu, "Display: 1220x2712 AMOLED LK Framebuffer");
	bar(216, 0xffffffffu, "Storage: UFS 4.1 UFSHCI | GIC: GICv3");

	fbc.scale = 2;
	fbc.x = 16;
	fbc.y = 320;
	fbc.fg = 0xff55ff55u;
	fbc.bg = 0xff000000u;

	dbg_puts("=== POCO X6 Pro (duchamp) DIAGNOSTIC ===\n");
	dbg_puts("dtb=");
	dbg_hex(dtb, 10);
	dbg_puts(" fb=");
	dbg_hex(LK_FB_BASE, 10);
	dbg_puts(" pitch=");
	dbg_dec(LK_FB_PITCH);
	dbg_puts(" panel=1220x2712\n");

	/* System Registers */
	uint64_t el, sctlr = 0, mpidr = 0;
	__asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
	el = (el >> 2) & 3;
	if (el == 2) {
		__asm__ volatile("mrs %0, sctlr_el2" : "=r"(sctlr));
	} else {
		__asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
	}
	__asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));

	dbg_puts("CurrentEL=EL");
	dbg_dec(el);
	dbg_puts(" SCTLR=");
	dbg_hex(sctlr, 8);
	dbg_puts(" MPIDR=");
	dbg_hex(mpidr, 8);
	dbg_puts(" CNTFRQ=");
	dbg_dec(dbg_freq());
	dbg_puts("\n");

	/* GICv3 probe */
	uint32_t gicd_ctlr = rd32(GICD_CTLR);
	uint32_t gicd_typer = rd32(GICD_TYPER);
	uint32_t gicd_iidr = rd32(GICD_IIDR);
	dbg_puts("GICv3: CTLR=");
	dbg_hex(gicd_ctlr, 8);
	dbg_puts(" TYPER=");
	dbg_hex(gicd_typer, 8);
	dbg_puts(" IIDR=");
	dbg_hex(gicd_iidr, 8);
	dbg_puts("\n");

	/* UFS 4.1 Host Controller probe */
	uint32_t ufs_cap = rd32(UFS_CAP);
	uint32_t ufs_ver = rd32(UFS_VER);
	uint32_t ufs_hcs = rd32(UFS_HCS);
	dbg_puts("UFS 4.1: CAP=");
	dbg_hex(ufs_cap, 8);
	dbg_puts(" VER=");
	dbg_hex(ufs_ver, 8);
	dbg_puts(" HCS=");
	dbg_hex(ufs_hcs, 8);
	dbg_puts(" (DP=");
	dbg_puts((ufs_hcs & 1) ? "READY" : "NOT_READY");
	dbg_puts(")\n");

	dbg_puts("\nBooting Android / Recovery in 5 seconds...\n");
	for (int s = 5; s > 0; s--) {
		dbg_puts("Countdown: ");
		dbg_dec(s);
		dbg_puts(" s\n");
		dbg_delay_ms(1000);
	}

	chain_android();
}
