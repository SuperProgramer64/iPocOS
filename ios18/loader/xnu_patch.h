/*
 * What this phone needs changed in the kernel image before it runs, and the kernel's symbols.
 * The kernel binary is the common one (DEVELOPMENT_ARM64_BCM2837), built for hardware that has a
 * PL011. The Galaxy A32 loader (mtkloader.c, run_xnu) found and fixed the same problems on MediaTek.
 *
 * Pure C with no MMIO of its own: tests/test_loader_units.py runs this on the Mac against the real
 * Mach-O. No pointer tables here: LK may load the loader anywhere, and nothing relocates it.
 */
#ifndef XNU_PATCH_H
#define XNU_PATCH_H

#include <stdint.h>

#define XNU_LC_SYMTAB       0x2u
#define XNU_LC_SEGMENT_64   0x19u
#define XNU_LC_UNIXTHREAD   0x5u
#define XNU_MH_MAGIC_64     0xfeedfacfu
/* cmd, cmdsize, flavor, count, then arm_thread_state64_t: x[29], fp, lr, sp, pc */
#define XNU_THREAD_PC_OFF   (16u + 32u * 8u)

#define INSN_RET            0xd65f03c0u
#define INSN_MOV_W0_1       0x52800020u
#define INSN_MOV_W0_0       0x52800000u
#define INSN_MSR_BPR1_XZR   0xd518cc7fu /* msr ICC_BPR1_EL1, xzr */
#define INSN_MSR_CTLR_XZR   0xd518cc9fu /* msr ICC_CTLR_EL1, xzr */

struct xnu_syms {
	uint64_t stub_slot, vc_colors, log, log_len;
	uint64_t uart_init, tx_ready, tx_data, rx_ready;
	uint64_t gic_cpu_init;
	uint64_t pe_state, first_avail, uart_initted, vinfo, kernel_map, panic_str, initproc;
};

/* What xnu_patch_kernel managed to do */
#define PATCH_UART_QUIET    (1u << 0) /* the PL011 driver no longer touches the MediaTek UART */
#define PATCH_VC_COLORS     (1u << 1) /* console colours are opaque */
#define PATCH_GIC_EOI       (1u << 2) /* every core clears EOImode in gic_v3_irq_cpu_init */

static inline int xnu_str_eq(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

static inline uint32_t xnu_rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline uint64_t xnu_rd64(const uint8_t *p)
{
	return (uint64_t)xnu_rd32(p) | (uint64_t)xnu_rd32(p + 4) << 32;
}

/* The kernel's first instruction's address from its LC_UNIXTHREAD, 0 if it has none. */
static inline uint64_t xnu_entry_va(const uint8_t *kernel)
{
	uint32_t ncmds = xnu_rd32(kernel + 16);
	const uint8_t *lc = kernel + 32;

	for (uint32_t i = 0; i < ncmds; i++) {
		if (xnu_rd32(lc) == XNU_LC_UNIXTHREAD && xnu_rd32(lc + 4) >= XNU_THREAD_PC_OFF + 8) {
			return xnu_rd64(lc + XNU_THREAD_PC_OFF);
		}
		lc += xnu_rd32(lc + 4);
	}
	return 0;
}

static inline void xnu_find_syms(const uint8_t *kernel, struct xnu_syms *s)
{
	uint32_t ncmds = xnu_rd32(kernel + 16), symoff = 0, nsyms = 0, stroff = 0;
	const uint8_t *lc = kernel + 32;

	*s = (struct xnu_syms){ 0 };
	for (uint32_t i = 0; i < ncmds; i++) {
		if (xnu_rd32(lc) == XNU_LC_SYMTAB) {
			symoff = xnu_rd32(lc + 8);
			nsyms = xnu_rd32(lc + 12);
			stroff = xnu_rd32(lc + 16);
		}
		lc += xnu_rd32(lc + 4);
	}
	for (uint32_t i = 0; i < nsyms; i++) {
		const uint8_t *e = kernel + symoff + i * 16u; /* nlist_64 */
		const char *n = (const char *)kernel + stroff + xnu_rd32(e);
		uint64_t v;

		/* Most symbols fall here: this runs uncached, over seventy thousand names. */
		if (n[0] != '_' || (n[1] != 'l' && n[1] != 'v' && n[1] != 'g' && n[1] != 'P' && n[1] != 'f' &&
		    n[1] != 'u' && n[1] != 'k' && n[1] != 'd' && n[1] != 'i')) {
			continue;
		}
		v = xnu_rd64(e + 8);
		if (xnu_str_eq(n, "_loader_stub_slot")) s->stub_slot = v;
		else if (xnu_str_eq(n, "_loader_log")) s->log = v;
		else if (xnu_str_eq(n, "_loader_log_len")) s->log_len = v;
		else if (xnu_str_eq(n, "_vc_colors")) s->vc_colors = v;
		else if (xnu_str_eq(n, "_vmapple_uart_init")) s->uart_init = v;
		else if (xnu_str_eq(n, "_vmapple_uart_transmit_ready")) s->tx_ready = v;
		else if (xnu_str_eq(n, "_vmapple_uart_transmit_data")) s->tx_data = v;
		else if (xnu_str_eq(n, "_vmapple_uart_receive_ready")) s->rx_ready = v;
		else if (xnu_str_eq(n, "_gic_v3_irq_cpu_init")) s->gic_cpu_init = v;
		else if (xnu_str_eq(n, "_PE_state")) s->pe_state = v;
		else if (xnu_str_eq(n, "_first_avail")) s->first_avail = v;
		else if (xnu_str_eq(n, "_uart_initted")) s->uart_initted = v;
		else if (xnu_str_eq(n, "_vinfo")) s->vinfo = v;
		else if (xnu_str_eq(n, "_kernel_map")) s->kernel_map = v;
		else if (xnu_str_eq(n, "_debugger_panic_str")) s->panic_str = v;
		else if (xnu_str_eq(n, "_initproc")) s->initproc = v;
	}
}

/*
 * slide: physical address - kernel virtual address of the image already copied to memory.
 * Returns the PATCH_* flags of what was done.
 */
static inline uint32_t xnu_patch_kernel(const struct xnu_syms *s, uint64_t slide)
{
	uint32_t done = 0;

	/*
	 * The kernel's serial driver is a PL011 one (vmapple_uart). At 0x11002000 this phone has a
	 * mediatek,mt6577-uart, which is a 16550: PL011's flag register (+0x18) is its modem status
	 * register, and transmit_ready spins until bit 5 clears, with no timeout. The first kprintf()
	 * after serial_init() (arm_init: "kprintf initialized", before PE_create_console) would stay
	 * there for ever, interrupts off, with nothing on the screen.
	 *
	 * serial_putc_crlf() puts each byte into loader_log before it calls uart_putc(), so nothing is
	 * lost by making the rest of the driver do nothing. Unlike the A32's loader this also stubs
	 * init: it writes PL011 values over this UART's registers, and Android runs here with
	 * mtk_printk_ctrl.disable_uart=1, so its clock is not known to be on.
	 */
	if (s->uart_init && s->tx_ready && s->tx_data && s->rx_ready) {
		volatile uint32_t *init = (volatile uint32_t *)(uintptr_t)(s->uart_init + slide);
		volatile uint32_t *ready = (volatile uint32_t *)(uintptr_t)(s->tx_ready + slide);
		volatile uint32_t *data = (volatile uint32_t *)(uintptr_t)(s->tx_data + slide);
		volatile uint32_t *rx = (volatile uint32_t *)(uintptr_t)(s->rx_ready + slide);

		init[0] = INSN_RET;
		ready[0] = INSN_MOV_W0_1;
		ready[1] = INSN_RET;
		data[0] = INSN_RET;
		rx[0] = INSN_MOV_W0_0;
		rx[1] = INSN_RET;
		done |= PATCH_UART_QUIET;
	}

	/*
	 * XNU's console writes 0x00rrggbb. Where LK left per-pixel alpha on (the A32 does) those pixels
	 * are fully transparent, and a working console looks exactly like a black screen.
	 * vc_colors[8][4]: column 2 is 32 bpp.
	 */
	if (s->vc_colors) {
		volatile uint32_t *c = (volatile uint32_t *)(uintptr_t)(s->vc_colors + slide);

		for (int i = 0; i < 8; i++) {
			c[i * 4 + 2] |= 0xff000000u;
		}
		done |= PATCH_VC_COLORS;
	}

	/*
	 * EOImode is per core, and the loader can only clear it on the core it runs on (A32: "with four
	 * cores iOS crawled on the one that worked"). Each core runs gic_v3_irq_cpu_init for itself, and
	 * there its write of zero to ICC_BPR1_EL1 becomes a write of zero to ICC_CTLR_EL1.
	 */
	if (s->gic_cpu_init) {
		volatile uint32_t *at = (volatile uint32_t *)(uintptr_t)(s->gic_cpu_init + slide);

		for (int i = 0; i < 256; i++) {
			if (at[i] == INSN_MSR_BPR1_XZR) {
				at[i] = INSN_MSR_CTLR_XZR;
				done |= PATCH_GIC_EOI;
				break;
			}
		}

	}
	return done;
}

#endif /* XNU_PATCH_H */
