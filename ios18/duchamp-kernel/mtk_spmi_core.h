/*
 * SPMI through MT6897's PMIF, the part with no hardware in it. Pure C, run on the Mac by tests/test_mtk_spmi.py.
 * The offsets are in the phone's own spmi-mtk-pmif.ko (mt6xxx_regs, software interface 2, the one Linux's driver uses);
 * the order is that of Linux's drivers/spmi/spmi-mtk-pmif.c, read and not copied.
 */
#ifndef MTK_SPMI_CORE_H
#define MTK_SPMI_CORE_H

#include <stdint.h>

#define MTK_PMIF_BASE      0x1cc04000ULL
#define MTK_PMIF_SW_STA    0x8a8u
#define MTK_PMIF_SW_WDATA  0x884u
#define MTK_PMIF_SW_RDATA  0x894u
#define MTK_PMIF_SW_ACC    0x880u
#define MTK_PMIF_SW_VLDCLR 0x8a4u

#define MTK_SPMI_FSM_IDLE     0u
#define MTK_SPMI_FSM_WFVLDCLR 6u

#define MTK_SPMI_SID_MT6363 4u  /* the power and volume-down keys */
#define MTK_SPMI_SID_MT6368 5u  /* VTP, the touch screen's 1.8 V */

/* EXT_REG_LONG: one byte at a 16 bit address */
static inline uint32_t mtk_spmi_read_word(uint32_t sid, uint32_t addr)
{
	return 3u << 30 | sid << 24 | (addr & 0xffffu);
}

static inline uint32_t mtk_spmi_write_word(uint32_t sid, uint32_t addr)
{
	return 3u << 30 | 1u << 29 | sid << 24 | (addr & 0xffffu);
}

static inline uint32_t mtk_spmi_fsm(uint32_t status)
{
	return (status >> 1) & 7u;
}

static inline int mtk_spmi_error(uint32_t status)
{
	return (status >> 18) & 1u;
}

#endif /* MTK_SPMI_CORE_H */
