/*
 * The Apple Device Tree this phone hands XNU. Pure C with no MMIO: tests/test_loader_units.py builds
 * it on the Mac and walks it the way pexpert/gen/device_tree.c does.
 *
 * Wire format: a node is its two counts, then ALL its properties, then its children. A property
 * added after the first child corrupts the tree: that is what stopped the image installed on
 * 2026-11-06 at 08:37 (docs/black-screen-analysis-2026-11-06.md).
 *
 * Addresses come from the phone's live device tree (private/duchamp-first-scan).
 */
#ifndef DUCHAMP_ADT_H
#define DUCHAMP_ADT_H

#include <stdint.h>
#include <stddef.h>
#include "identity.h"

#ifndef XNU_PHYS_BASE
/*
 * 5.83 GiB: 0x1c0000000-0x32d3fffff is the largest free run (/proc/iomem), then a reserved one. More than 1 GiB also
 * makes the kernel use 16 KiB pages, as iOS's binaries want. It was 0x80000000 + 496 MiB before; with that window
 * XNU panicked on the phone in pmap_enter when init touched 64 MB (a page table entry still set after being
 * cleared), and QEMU did not. Whether this window is what cures that is what the next run says.
 */
/*
 * 7.83 GiB since 2026-11-07: from 0x140000000, two runs of /proc/iomem joined across mblock-8-dramc-rk0, 8 KiB at
 * 0x1bfffe000 (nomap), which the kernel neither maps nor hands out (ram_hole=, osfmk/arm64/hakios_ram_hole.h).
 * 0x138000000 and below is ssmr-reserved-cma-memory and the modem's; 0x32d400000 and up is reserved.
 */
#define XNU_PHYS_BASE          0x140000000ULL
#define XNU_MEM_SIZE           0x1ed400000ULL
#define XNU_RAM_HOLE_PA        0x1bfffe000ULL
#define XNU_RAM_HOLE_SIZE      0x2000ULL
#endif
#define XNU_VIRT_BASE          0xFFFFFFF004000000ULL /* the kernel's text is 48 MiB above it */

#define PANIC_LOG_SIZE         0x100000ULL
/* Carved off the top: XNU maps it but never allocates there (ios-viva, mkadt.py). */
#define PANIC_LOG_BASE         (XNU_PHYS_BASE + XNU_MEM_SIZE - PANIC_LOG_SIZE)
#define XNU_DRAM_SIZE          (XNU_MEM_SIZE - PANIC_LOG_SIZE)

#define NVRAM_BANK_SIZE        0x2000u
#define ADT_MAX_SIZE           0x40000u

/* The phone's. tools/qemu_duchamp.py builds the same tree with QEMU's virt board in their place. */
#ifndef SOC_BASE
#define SOC_BASE               0x0c000000ULL
#define SOC_SIZE               0x14000000ULL
/* /interrupt-controller reg. Measured ([gicr]): 8 redistributors 0x20000 apart, no VLPI pages; 0x100000 is the rest. */
#define GICD_PA                0x0c400000ULL
#define GICD_SIZE              0x40000ULL
#define GICR_PA                0x0c440000ULL
#define GICR_SIZE              0x200000ULL
#define UART0_PA               0x11002000ULL /* /soc/serial@11002000, mediatek,mt6577-uart */
#define UART0_COMPATIBLE       "mediatek,mt6577-uart"
#endif

/*
 * The processors XNU gets, in the order it takes them (boot-arg cpus=, the first N). The boot core is LK's, a
 * Cortex-A510. /cpus on the phone: cpu@0-3 Cortex-A510 (reg 0x000-0x300), cpu@100-102 and cpu@200 Cortex-A715
 * (0x400-0x700). The big ones come first, as xnuloader's list has it, and the fourth A510 last: it is the
 * watcher's (duchamp_xnu.c, WATCH_MPIDR), which seven cores leave alone.
 */
#ifndef XNU_CORES
#define XNU_CORES 1
#endif
#ifndef ADT_CPU_REGS
#define ADT_CPU_REGS 0x000, 0x400, 0x500, 0x600, 0x700, 0x100, 0x200, 0x300
#endif
#ifndef ADT_CPU_IS_SMALL
#define ADT_CPU_IS_SMALL(reg) ((reg) < 0x400u)
#endif
#ifndef ADT_PSCI_METHOD
#define ADT_PSCI_METHOD "smc"
#endif

#ifndef PANEL_W
#define PANEL_W                1220u
#define PANEL_H                2712u
#endif

struct adt_params {
	uint64_t rd_pa, rd_size;
	uint64_t rd1_pa, rd1_size; /* the second disk, /dev/md1; size 0: none */
	uint64_t cntfrq;
	uint64_t seed_mix;
	int uart0; /* only when xnu_patch_kernel made the kernel's PL011 driver harmless */
};

struct dt_writer {
	uint8_t *base, *cur, *end;
	int overflow;
	uint32_t scratch[2];
	uint32_t *counts[16];
	int depth;
};

static inline size_t adt_strlen(const char *s)
{
	size_t len = 0;
	while (*s++) len++;
	return len;
}

static inline int adt_streq(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

static inline void adt_zero(uint8_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++) p[i] = 0;
}

static inline void adt_copy(uint8_t *d, const uint8_t *s, size_t n)
{
	for (size_t i = 0; i < n; i++) d[i] = s[i];
}

static inline void dt_prop(struct dt_writer *w, const char *name, const void *data, uint32_t len)
{
	uint64_t padded = ((uint64_t)len + 3) & ~3ULL;
	uint32_t name_len = (uint32_t)adt_strlen(name);

	if (w->overflow || name_len > 31 || (uint64_t)(w->end - w->cur) < 36 + padded) {
		w->overflow = 1;
		return;
	}
	adt_zero(w->cur, 36 + padded);
	adt_copy(w->cur, (const uint8_t *)name, name_len);
	w->cur[32] = (uint8_t)len;
	w->cur[33] = (uint8_t)(len >> 8);
	w->cur[34] = (uint8_t)(len >> 16);
	w->cur[35] = (uint8_t)(len >> 24);
	adt_copy(w->cur + 36, (const uint8_t *)data, len);
	w->cur += 36 + padded;
	w->counts[w->depth - 1][0]++;
}

static inline void dt_prop_str(struct dt_writer *w, const char *name, const char *val)
{
	dt_prop(w, name, val, (uint32_t)adt_strlen(val) + 1);
}

static inline void dt_prop_u32(struct dt_writer *w, const char *name, uint32_t val)
{
	dt_prop(w, name, &val, sizeof(val));
}

static inline void dt_prop_u64(struct dt_writer *w, const char *name, uint64_t val)
{
	dt_prop(w, name, &val, sizeof(val));
}

static inline void dt_prop_padded(struct dt_writer *w, const char *name, const char *value, uint32_t size)
{
	uint8_t field[64];
	uint32_t n = (uint32_t)adt_strlen(value);

	adt_zero(field, sizeof(field));
	adt_copy(field, (const uint8_t *)value, n < sizeof(field) ? n : sizeof(field));
	dt_prop(w, name, field, size);
}

static inline void dt_begin(struct dt_writer *w, const char *name)
{
	if (w->depth > 0) w->counts[w->depth - 1][1]++;
	if (w->overflow || (uint64_t)(w->end - w->cur) < 8) {
		w->overflow = 1;
		w->counts[w->depth++] = w->scratch;
		return;
	}
	w->counts[w->depth++] = (uint32_t *)(void *)w->cur;
	adt_zero(w->cur, 8);
	w->cur += 8;
	dt_prop_str(w, "name", name);
}

static inline void dt_end(struct dt_writer *w)
{
	w->depth--;
}

static inline void dt_identity(struct dt_writer *w, const struct identity_prop *props, uint32_t count, const unsigned char *data)
{
	for (uint32_t i = 0; i < count; i++) {
		if (adt_streq(props[i].name, "artwork-display-gamut")) {
			dt_prop(w, props[i].name, "sRGB", 5);
			continue;
		}
		dt_prop(w, props[i].name, data + props[i].offset, props[i].length);
	}
}

/* The NVRAM proxy image: an empty CHRP store */
static inline void nvram_chrp_header(uint8_t *h, uint8_t sig, uint32_t bytes, const char *name)
{
	uint16_t blocks = (uint16_t)(bytes / 16), sum;

	adt_zero(h, 16);
	h[0] = sig;
	h[2] = (uint8_t)blocks;
	h[3] = (uint8_t)(blocks >> 8);
	adt_copy(h + 4, (const uint8_t *)name, adt_strlen(name));
	sum = h[0];
	for (int i = 2; i < 16; i++) sum += h[i];
	while (sum > 0xff) sum = (sum & 0xff) + (sum >> 8);
	h[1] = (uint8_t)sum;
}

static inline void build_nvram_image(uint8_t *image)
{
	uint32_t lo = 1, hi = 0, generation = 1, adler;

	adt_zero(image, NVRAM_BANK_SIZE);
	nvram_chrp_header(image, 0x5a, 0x20, "nvram");
	nvram_chrp_header(image + 0x20, 0x70, NVRAM_BANK_SIZE - 0x20, "common");
	adt_copy(image + 20, (const uint8_t *)&generation, 4);
	for (uint32_t i = 20; i < NVRAM_BANK_SIZE; i++) {
		lo = (lo + image[i]) % 65521;
		hi = (hi + lo) % 65521;
	}
	adler = (hi << 16) | lo;
	adt_copy(image + 16, (const uint8_t *)&adler, 4);
}

/* Builds the tree at dt; returns its length, 0 if it did not fit. */
static inline uint32_t build_adt(uint8_t *dt, const struct adt_params *p)
{
	static uint8_t nvram_img[NVRAM_BANK_SIZE];
	struct dt_writer w = { .base = dt, .cur = dt, .end = dt + ADT_MAX_SIZE, .depth = 0 };
	uint8_t seed[64];

	for (unsigned i = 0; i < sizeof(seed); i++) {
		seed[i] = (uint8_t)(i * 41 + 7) ^ (uint8_t)(p->seed_mix >> (i & 31));
	}

	dt_begin(&w, "device-tree");
	dt_identity(&w, identity_root, sizeof(identity_root) / sizeof(identity_root[0]), identity_root_data);
	dt_prop_str(&w, "platform-name", "t8120");
	dt_prop_padded(&w, "serial-number", "DUCHAMP00POCOX6P", 32);
	dt_prop_padded(&w, "mlb-serial-number", "DUCHAMP00POCOX6PMLB", 32);
	dt_prop_padded(&w, "model-number", "MQAC2", 32);
	dt_prop_padded(&w, "region-info", "LL/A", 32);
	dt_prop_padded(&w, "regulatory-model-number", "A1865", 32);
	dt_prop_u32(&w, "#address-cells", 2);
	dt_prop_u32(&w, "#size-cells", 2);

	dt_begin(&w, "chosen");
	dt_prop_str(&w, "darwin-board", "duchamp");
	dt_prop(&w, "random-seed", seed, sizeof(seed));
	dt_prop_u64(&w, "dram-base", XNU_PHYS_BASE);
	dt_prop_u64(&w, "dram-size", XNU_DRAM_SIZE);
	dt_prop_u32(&w, "debug-enabled", 1);
	dt_prop_u32(&w, "embedded-panic-log-size", (uint32_t)PANIC_LOG_SIZE);
	dt_prop_u32(&w, "display-scale", 3);
	dt_prop_u32(&w, "display-rotation", 0);
	dt_prop_str(&w, "psci-method", ADT_PSCI_METHOD);
	{
		/* 48 bytes: iBoot's SHA-384 of the manifest (ios-viva, mkadt.py); a stand-in */
		static const uint8_t manifest_hash[48] = { 'd', 'u', 'c', 'h', 'a', 'm', 'p' };
		static const uint8_t no_behavior[16];
		/* locally administered, synthetic */
		static const uint8_t wifi_address[6] = { 0x02, 0x44, 0x55, 0x43, 0x48, 0x01 };
		static const uint8_t bluetooth_address[6] = { 0x02, 0x44, 0x55, 0x43, 0x48, 0x02 };

		dt_prop(&w, "boot-manifest-hash", manifest_hash, sizeof(manifest_hash));
		dt_prop(&w, "software-behavior", no_behavior, sizeof(no_behavior));
		dt_prop(&w, "mac-address-wifi0", wifi_address, sizeof(wifi_address));
		dt_prop(&w, "mac-address-bluetooth0", bluetooth_address, sizeof(bluetooth_address));
	}
	dt_prop_str(&w, "crypto-hash-method", "sha2-384");
	dt_prop_str(&w, "firmware-version", "iBoot-8422.100.650");
	dt_prop_u64(&w, "unique-chip-id", 0x4455434800000001ULL); /* 'DUCH' + 1, synthetic */
	dt_prop_u32(&w, "chip-id", 0x8015);
	dt_prop_u32(&w, "board-id", 0x06);
#ifdef ADT_LIKE_XNULOADER
	/* an experiment of tools/qemu_duchamp.py --ref-adt: the board as xnuloader/loader.c describes it */
	dt_prop_u32(&w, "certificate-production-status", 1);
	dt_prop_u32(&w, "certificate-security-mode", 1);
	dt_prop_u32(&w, "effective-production-status-ap", 1);
	dt_prop_u32(&w, "effective-security-mode-ap", 1);
	dt_prop_u32(&w, "secure-boot", 1);
	dt_prop_u32(&w, "production-cert", 1);
	dt_prop_u32(&w, "development-cert", 0);
#else
	/* dev-fused, undemoted board: mobileactivationd's native branch (ios-viva, mkadt.py) */
	dt_prop_u32(&w, "certificate-production-status", 0);
	dt_prop_u32(&w, "effective-production-status-ap", 0);
	dt_prop_u32(&w, "certificate-security-mode", 1);
	dt_prop_u32(&w, "effective-security-mode-sep", 1);
#endif

	build_nvram_image(nvram_img);
	dt_prop_u32(&w, "nvram-bank-size", NVRAM_BANK_SIZE);
	dt_prop_u32(&w, "nvram-bank-count", 1);
	dt_prop_u32(&w, "nvram-current-bank", 0);
	dt_prop(&w, "nvram-proxy-data", nvram_img, sizeof(nvram_img));

#ifndef ADT_LIKE_XNULOADER
	/* Children last. Local boot policy: SIP relaxed (ios-viva, kern_csr.c) */
	dt_begin(&w, "asmb");
	dt_prop_u64(&w, "lp-sip0", 0x6f);
	dt_prop_u32(&w, "lp-sip1", 1);
	dt_end(&w);
#endif

	dt_begin(&w, "memory-map");
	{
		uint64_t rd_spec[2] = { p->rd_pa, p->rd_size };
		dt_prop(&w, "RAMDisk", rd_spec, sizeof(rd_spec));
		if (p->rd1_size) {
			uint64_t rd1_spec[2] = { p->rd1_pa, p->rd1_size };

			dt_prop(&w, "RAMDisk1", rd1_spec, sizeof(rd1_spec));
		}
	}
	dt_end(&w);
	dt_end(&w); /* chosen */

	dt_begin(&w, "pram");
	{
		uint64_t pram_reg[2] = { PANIC_LOG_BASE, PANIC_LOG_SIZE };
		dt_prop(&w, "reg", pram_reg, sizeof(pram_reg));
	}
	dt_end(&w);

	dt_begin(&w, "defaults");
	dt_prop_u32(&w, "kern.vm_compressor", 2);
#ifndef ADT_LIKE_XNULOADER
	dt_prop_u32(&w, "no-effaceable-storage", 1);
#endif
	dt_end(&w);

	dt_begin(&w, "product");
	dt_identity(&w, identity_product, sizeof(identity_product) / sizeof(identity_product[0]), identity_product_data);
	dt_end(&w);

	dt_begin(&w, "options");
	dt_end(&w);

#ifndef ADT_LIKE_XNULOADER
	dt_begin(&w, "buttons");
	dt_prop(&w, "button-names", "volup\0voldown\0hold\0", 19);
	dt_prop_u32(&w, "home-button-type", 2);
	dt_prop_u32(&w, "opposed-power-vol-buttons", 1);
	dt_end(&w);
#endif

	dt_begin(&w, "cpus");
	unsigned has_small = 0, has_fast = 0;
	static const uint32_t capacity_regs[] = { ADT_CPU_REGS };
	for (unsigned i = 0; i < XNU_CORES; i++) {
		if (ADT_CPU_IS_SMALL(capacity_regs[i])) has_small = 1; else has_fast = 1;
	}
	const unsigned heterogeneous = has_small && has_fast;
	for (uint32_t cpu = 0; cpu < XNU_CORES; cpu++) {
	static const uint32_t cpu_regs[] = { ADT_CPU_REGS };
	const uint32_t reg = cpu_regs[cpu];
	char cpu_name[5] = { 'c', 'p', 'u', (char)('0' + cpu), 0 };

	dt_begin(&w, cpu_name);
	dt_prop_str(&w, "device_type", "cpu");
	dt_prop_str(&w, "compatible", "arm,armv8");
	dt_prop_str(&w, "state", cpu == 0 ? "running" : "waiting");
	dt_prop_u32(&w, "reg", reg);
	dt_prop_u32(&w, "cpu-id", cpu);
	dt_prop_u32(&w, "cluster-id", heterogeneous && !ADT_CPU_IS_SMALL(reg));
	dt_prop_u32(&w, "cluster-type", heterogeneous ? (ADT_CPU_IS_SMALL(reg) ? 'E' : 'P') : 0);
	dt_prop_u32(&w, "die-cluster-id", heterogeneous && !ADT_CPU_IS_SMALL(reg));
	dt_prop_u32(&w, "cluster-core-id", heterogeneous ? ((reg >> 8) & 3) : cpu);
	dt_prop_u32(&w, "l2-cache-id", reg >> 8);
	dt_prop_u32(&w, "l3-cache-id", 0);
	dt_prop_u32(&w, "timebase-frequency", (uint32_t)p->cntfrq);
	dt_prop_u32(&w, "fixed-frequency", (uint32_t)p->cntfrq);
	dt_prop_u32(&w, "clock-frequency", ADT_CPU_IS_SMALL(reg) ? 2200000000U : 3200000000U);
	dt_prop_u32(&w, "bus-frequency", 100000000);
	dt_prop_u32(&w, "memory-frequency", 1866000000);
	dt_prop_u32(&w, "peripheral-frequency", (uint32_t)p->cntfrq);
	if (ADT_CPU_IS_SMALL(reg)) {
		dt_prop_u32(&w, "small-core", 1);
	}
	dt_end(&w);
	}
	dt_end(&w);

	dt_begin(&w, "arm-io");
	dt_prop_str(&w, "device_type", "duchamp");
	{
		uint64_t ranges[3] = { 0, SOC_BASE, SOC_SIZE };
		dt_prop(&w, "ranges", ranges, sizeof(ranges));
	}
	dt_prop_u32(&w, "#address-cells", 2);
	dt_prop_u32(&w, "#size-cells", 2);

	dt_begin(&w, "gic");
	dt_prop_str(&w, "device_type", "interrupt-controller");
	dt_prop_str(&w, "compatible", "arm,gic-v3");
	{
		uint64_t gic_reg[4] = { GICD_PA - SOC_BASE, GICD_SIZE, GICR_PA - SOC_BASE, GICR_SIZE };
		dt_prop(&w, "reg", gic_reg, sizeof(gic_reg));
	}
	dt_end(&w);

#ifndef ADT_LIKE_XNULOADER
	/* watchdogd: no Apple PMU to set a boot stage in */
	dt_begin(&w, "wdt");
	dt_prop_u32(&w, "no-pmu", 1);
	dt_end(&w);

	dt_begin(&w, "disp0");
	dt_prop_str(&w, "device_type", "display-subsystem");
	dt_prop_str(&w, "compatible", "sweet,display");
	dt_prop_u32(&w, "canvas-width", PANEL_W);
	dt_prop_u32(&w, "canvas-height", PANEL_H);
	dt_end(&w);
#endif

	/*
	 * serial_init() registers its PL011 driver for any node of this name, and only then does
	 * kprintf reach loader_log. So: the node stays while that driver has been made harmless
	 * (xnu_patch.h), and goes if it has not, in which case serial_init() finds no serial port and
	 * kprintf falls back to the console.
	 */
	if (p->uart0) {
		dt_begin(&w, "uart0");
		dt_prop_str(&w, "device_type", "uart");
		dt_prop_str(&w, "compatible", UART0_COMPATIBLE);
		{
			uint64_t uart_reg[2] = { UART0_PA - SOC_BASE, 0x1000 };
			dt_prop(&w, "reg", uart_reg, sizeof(uart_reg));
		}
		dt_prop_u32(&w, "boot-console", 1);
		dt_end(&w);
	}

	dt_end(&w); /* arm-io */
	dt_end(&w); /* device-tree */

	return w.overflow || w.depth != 0 ? 0 : (uint32_t)(w.cur - w.base);
}

#endif /* DUCHAMP_ADT_H */
