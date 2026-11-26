/*
 * start.S: Bare-metal entry point for POCO X6 Pro (duchamp, MT6897)
 *
 * The exit paths follow the Galaxy A32's mtkloader/start.S: the same way out to XNU, the same way
 * back from it (caches cleaned before they go off), the same second core.
 */
.global _start
.global jump_to_xnu
.global loader_return_entry
.global watcher_entry
.global psci_cpu_on
.global smc_call
.global psci_cpu_off
.global psci_system_reset
.global chain_stub
.global chain_stub_end
.global mmu_on
.section .text.boot

_start:
    b       entry               /* code0: branch to entry */
    .word   0                   /* code1 */
    .quad   0x00000             /* text_offset */
    .quad   0x02000000          /* image_size: package_xnu_boot.py writes the real one */
    .quad   0x0a                /* flags: LE, 4KB, anywhere */
    .quad   0                   /* res2 */
    .quad   0                   /* res3: package_xnu_boot.py writes the ramdisk's size here */
    .quad   0                   /* res4 */
    .ascii  "ARM\x64"           /* magic */
    .word   0                   /* res5 */

entry:
    msr     daifset, #0xf       /* disable all interrupts */
    mov     x19, x0             /* preserve DTB in x19 */

    /* Setup exception vector */
    mrs     x1, CurrentEL
    lsr     x1, x1, #2
    adrp    x2, duchamp_vectors
    add     x2, x2, :lo12:duchamp_vectors
    cmp     x1, #2
    b.ne    1f
    msr     vbar_el2, x2
    b       2f
1:  msr     vbar_el1, x2
2:
    /* Clear BSS (PC-relative, works at any 4K-aligned load address) */
    adrp    x0, __bss_start
    add     x0, x0, :lo12:__bss_start
    adrp    x1, __bss_end
    add     x1, x1, :lo12:__bss_end
3:  cmp     x0, x1
    b.ge    4f
    str     xzr, [x0], #8
    b       3b
4:
    /* Stack inside our own image (DRAM), NOT below _start (0x3fff8000 is not DRAM) */
    adrp    x0, __stack_top
    add     x0, x0, :lo12:__stack_top
    mov     sp, x0
    /* Call C entry point with DTB pointer */
    mov     x0, x19
    bl      duchamp_main

5:  wfe
    b       5b

/*
 * jump_to_xnu(entry_pa, boot_args_pa): enter XNU at EL1h, MMU and caches off, x0 = boot_args.
 *
 * From EL2 this also has to leave EL1 a machine it can run on, because nothing else will: LK's EL2
 * state is unknown, and most of these registers reset to UNKNOWN. HCR_EL2 goes first, since E2H
 * changes what CPTR_EL2 and CNTHCTL_EL2 mean. Same values as Linux's init_el2 (CPTR_EL2 0x33ff: no
 * FP/SVE traps; timers and the GIC's system registers reachable from EL1). EL1 reads MIDR and MPIDR
 * through VPIDR and VMPIDR, and XNU finds its boot processor and redistributor by MPIDR.
 */
jump_to_xnu:
    msr     daifset, #0xf
    mov     x16, x0
    mov     x0, x1
    mrs     x2, CurrentEL
    lsr     x2, x2, #2
    cmp     x2, #2
    b.ne    1f

    mov     x2, #(1 << 31)      /* RW: EL1 is AArch64 */
    orr     x2, x2, #(1 << 1)   /* SWIO */
    msr     hcr_el2, x2
    isb
    mov     x2, #0x33ff
    msr     cptr_el2, x2
    msr     hstr_el2, xzr
    mrs     x2, cnthctl_el2
    orr     x2, x2, #3          /* EL1PCTEN | EL1PCEN */
    msr     cnthctl_el2, x2
    msr     cntvoff_el2, xzr
    mrs     x2, midr_el1
    msr     vpidr_el2, x2
    mrs     x2, mpidr_el1
    msr     vmpidr_el2, x2
    mrs     x2, pmcr_el0
    ubfx    x2, x2, #11, #5     /* every counter to EL1 */
    msr     mdcr_el2, x2
    msr     vttbr_el2, xzr
    mrs     x2, icc_sre_el2
    orr     x2, x2, #0x1        /* SRE */
    orr     x2, x2, #0x8        /* Enable: EL1 may use its own ICC_SRE_EL1 */
    msr     icc_sre_el2, x2
    isb
    ldr     x2, =0x30d00800     /* SCTLR_EL1: RES1 bits only, MMU and caches off */
    msr     sctlr_el1, x2
    mov     x2, #0x3c5          /* EL1h, DAIF masked */
    msr     spsr_el2, x2
    msr     elr_el2, x16
    ic      iallu
    dsb     sy
    isb
    eret

1:  mrs     x2, sctlr_el1
    bic     x2, x2, #0x1
    bic     x2, x2, #0x4
    bic     x2, x2, #0x1000
    msr     sctlr_el1, x2
    isb
    ic      iallu
    dsb     sy
    isb
    br      x16
    .ltorg

/* Fault handling */
.macro vec off
    .balign 0x80
    mov     x0, #\off
    b       fault_common
.endm

fault_common:
    mrs     x4, CurrentEL
    lsr     x4, x4, #2
    cmp     x4, #2
    b.ne    1f
    mrs     x1, esr_el2
    mrs     x2, elr_el2
    mrs     x3, far_el2
    b       2f
1:  mrs     x1, esr_el1
    mrs     x2, elr_el1
    mrs     x3, far_el1
2:  adrp    x5, __stack_top
    add     x5, x5, :lo12:__stack_top
    mov     sp, x5
    bl      fbdiag_fault
3:  wfe
    b       3b

    .balign 0x800
duchamp_vectors:
    vec 0x000
    vec 0x080
    vec 0x100
    vec 0x180
    vec 0x200
    vec 0x280
    vec 0x300
    vec 0x380
    vec 0x400
    vec 0x480
    vec 0x500
    vec 0x580
    vec 0x600
    vec 0x680
    vec 0x700
    vec 0x780

/*
 * loader_return_entry: XNU comes back here (loader_stub_slot[1], osfmk/arm64/loader_return.c): after
 * a panic or an orderly end with the MMU on and this 2 MiB block mapped 1:1, or from its early
 * exception vector with the MMU off, or at a checkpoint.
 * x0 = log_pa, x1 = log_len, x2 = reason, x3 = code/ESR, x4 = ELR, x5 = FAR, x6 = LR, x7 = SP
 *
 * What XNU has only in its caches (its log, its stack) goes to RAM before they go off, and its
 * vectors go too: they are virtual addresses, and a fault here would otherwise jump into nothing.
 */
loader_return_entry:
    msr     daifset, #0xf
    mov     x19, x0
    mov     x20, x1
    mov     x21, x2
    mov     x22, x3
    mov     x23, x4
    mov     x24, x5
    mov     x25, x6
    mov     x26, x7
    bl      dcache_clean_all
    mrs     x9, sctlr_el1
    bic     x9, x9, #0x1
    bic     x9, x9, #0x4
    bic     x9, x9, #0x1000
    msr     sctlr_el1, x9
    isb
    ic      iallu
    tlbi    vmalle1
    dsb     sy
    isb
    adrp    x9, duchamp_vectors
    add     x9, x9, :lo12:duchamp_vectors
    msr     vbar_el1, x9
    adrp    x9, __stack_top
    add     x9, x9, :lo12:__stack_top
    mov     sp, x9
    mov     x0, x19
    mov     x1, x20
    mov     x2, x21
    mov     x3, x22
    mov     x4, x23
    mov     x5, x24
    mov     x6, x25
    mov     x7, x26
    bl      xnu_checkpoint_return
1:  wfe
    b       1b

/* Clean and invalidate every data/unified cache level up to the point of coherency, by set/way. */
dcache_clean_all:
    mrs     x0, clidr_el1
    and     w3, w0, #0x07000000
    lsr     w3, w3, #23          /* LoC * 2 */
    cbz     w3, 5f
    mov     w10, #0              /* level * 2 */
1:  add     w2, w10, w10, lsr #1 /* level * 3 */
    lsr     w1, w0, w2
    and     w1, w1, #7
    cmp     w1, #2
    b.lt    4f                   /* no data cache at this level */
    msr     csselr_el1, x10
    isb
    mrs     x1, ccsidr_el1
    and     w2, w1, #7
    add     w2, w2, #4           /* log2(line size) */
    ubfx    w4, w1, #3, #10      /* ways - 1 */
    clz     w5, w4
    ubfx    w7, w1, #13, #15     /* sets - 1 */
2:  mov     w9, w4
3:  lsl     w6, w9, w5
    orr     w11, w10, w6
    lsl     w6, w7, w2
    orr     w11, w11, w6
    dc      cisw, x11
    subs    w9, w9, #1
    b.ge    3b
    subs    w7, w7, #1
    b.ge    2b
4:  add     w10, w10, #2
    cmp     w3, w10
    b.gt    1b
5:  dsb     sy
    isb
    ret

/*
 * chain_stub(dtb, dest, src, bytes, entry), copied out of the way and run from there: moves Android's
 * kernel down over this very loader and starts it, as LK would have: x0 the device tree, x1-x3 zero,
 * interrupts masked, MMU and data cache off (LK left them off and nothing here turned them on).
 * Position independent. The Galaxy A32's, mtkloader/start.S.
 */
chain_stub:
1:  ldr     x6, [x2], #8
    str     x6, [x1], #8
    subs    x3, x3, #8
    b.hi    1b
    dsb     sy
    ic      iallu
    dsb     sy
    isb
    mov     x1, xzr
    mov     x2, xzr
    mov     x3, xzr
    br      x4
chain_stub_end:

/* A warm reset: the RAM stays, and with it the log in the ramoops zone. Returns only if refused. */
psci_system_reset:
    ldr     x0, =0x84000009
    smc     #0
    ret
    .ltorg

/* PSCI CPU_OFF: this core stops here, and XNU's PSCI CPU_ON finds it off */
psci_cpu_off:
    movz    x0, #0x8400, lsl #16
    movk    x0, #0x0002
    smc     #0
1:  wfe
    b       1b

/* smc_call(fn, a1, a2): the firmware's answer in x0 */
smc_call:
    smc     #0
    ret

/* psci_cpu_on(mpidr, entry_pa, context): 0 on success */
psci_cpu_on:
    mov     x3, x2
    mov     x2, x1
    mov     x1, x0
    ldr     x0, =0xc4000003
    smc     #0
    ret
    .ltorg

/* Second core, started by PSCI CPU_ON while XNU runs on the first: MMU and caches off. */
watcher_entry:
    msr     daifset, #0xf
    mrs     x1, CurrentEL
    lsr     x1, x1, #2
    adrp    x2, duchamp_vectors
    add     x2, x2, :lo12:duchamp_vectors
    cmp     x1, #2
    b.ne    1f
    msr     vbar_el2, x2
    b       2f
1:  msr     vbar_el1, x2
2:  adrp    x9, __watch_stack_top
    add     x9, x9, :lo12:__watch_stack_top
    mov     sp, x9
    bl      watcher_main
3:  wfe
    b       3b

/*
 * mmu_on(l1_table_pa), EL1 only: 4K granule, 39-bit addresses, MAIR attr 0 device nGnRnE, attr 1
 * normal write-back. Inner shareable, so this core's cached reads see what XNU's core has in its
 * caches: its variables, which nothing writes back to RAM while it runs.
 */
mmu_on:
    ldr     x1, =0xff00
    msr     mair_el1, x1
    ldr     x1, =0x200803519     /* IPS 40 bit, EPD1, SH0 inner, ORGN0/IRGN0 WB, T0SZ 25 */
    msr     tcr_el1, x1
    msr     ttbr0_el1, x0
    isb
    tlbi    vmalle1
    dsb     sy
    isb
    mrs     x1, sctlr_el1
    orr     x1, x1, #0x1
    orr     x1, x1, #0x4
    orr     x1, x1, #0x1000
    msr     sctlr_el1, x1
    isb
    ret
    .ltorg
