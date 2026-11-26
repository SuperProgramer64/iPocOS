#ifndef IPOCOS_TOUCH_PICKER_H
#define IPOCOS_TOUCH_PICKER_H

#include "hakios.ft_core.h"

#define TP_SPI_PHYS    0x11012000ULL
#define TP_PERI_PHYS   0x11036000ULL
#define TP_GPIO_PHYS   0x10005000ULL
#define TP_PERI_STA    0x10u
#define TP_PERI_SET    0x24u
#define TP_PERI_CLR    0x28u
#define TP_SPI2_GATE   (1u << 14)

#define TP_SPI_CFG0    0x00u
#define TP_SPI_CFG1    0x04u
#define TP_SPI_TX      0x10u
#define TP_SPI_RX      0x14u
#define TP_SPI_CMD     0x18u
#define TP_SPI_STATUS0 0x1cu
#define TP_SPI_PAD     0x24u
#define TP_SPI_CFG2    0x28u
#define TP_SPI_CFG3    0x40u

#define TP_CMD_ACT       (1u << 0)
#define TP_CMD_RESUME    (1u << 1)
#define TP_CMD_RST       (1u << 2)
#define TP_CMD_PAUSE_EN  (1u << 4)
#define TP_CMD_TXMSBF    (1u << 12)
#define TP_CMD_RXMSBF    (1u << 13)
#define TP_CMD_FINISH_IE (1u << 16)
#define TP_CMD_PAUSE_IE  (1u << 17)
#define TP_CMD_NONIDLE   (1u << 19)
#define TP_CMD_TICK3     (3u << 22)
#define TP_SPI_FIFO      32u
#define TP_SCK_TICKS     3u

#define TP_PIN_SPI_FIRST 11u
#define TP_PIN_RESET     60u
#define TP_PIN_IRQ       9u
#define TP_PIN_AVDD      73u

#define TP_SID_MT6368    5u
#define TP_VTP_ENABLE    0x1c87u

#define TP_MAX_X         19520u
#define TP_MAX_Y         43392u
#define TP_MAX_TOUCHES   10u
#define TP_REPORT_BYTES  (FT_REPORT_HEAD + FT_SLOT_BYTES * TP_MAX_TOUCHES)
#define TP_FRAME_MAX     (FT_HEADER + TP_REPORT_BYTES + 2u)

static uint8_t tp_frame_tx[TP_FRAME_MAX];
static uint8_t tp_frame_rx[TP_FRAME_MAX];
static uint8_t tp_report_buf[TP_REPORT_BYTES];
static int tp_ready;
static uint64_t tp_reset_ticks;
static uint64_t tp_last_probe_ticks;

static const uint32_t tp_pins[] = {TP_PIN_RESET, TP_PIN_IRQ, TP_PIN_AVDD,
    TP_PIN_SPI_FIRST, TP_PIN_SPI_FIRST + 1, TP_PIN_SPI_FIRST + 2, TP_PIN_SPI_FIRST + 3};
static const uint32_t tp_spi_config[] = {
    TP_SPI_CFG0, TP_SPI_CFG1, TP_SPI_CFG2, TP_SPI_CFG3, TP_SPI_PAD, TP_SPI_CMD
};
struct tp_pin_state {
    uint8_t mode, output, value;
};
static struct tp_pin_state tp_old_pins[sizeof(tp_pins) / sizeof(tp_pins[0])];
static uint32_t tp_old_spi[sizeof(tp_spi_config) / sizeof(tp_spi_config[0])];
static int tp_old_clock_gated;
static int tp_enabled_vtp;

static void tp_save_pins(void)
{
    for (unsigned i = 0; i < sizeof(tp_pins) / sizeof(tp_pins[0]); i++) {
        uint32_t pin = tp_pins[i], bank = (pin / 32u) * 0x10u, bit = 1u << (pin % 32u);
        uint32_t mode = rd32(TP_GPIO_PHYS + 0x300u + (pin / 8u) * 0x10u);
        tp_old_pins[i] = (struct tp_pin_state){
            (mode >> ((pin % 8u) * 4u)) & 15u,
            (rd32(TP_GPIO_PHYS + bank) & bit) != 0,
            (rd32(TP_GPIO_PHYS + 0x100u + bank) & bit) != 0
        };
    }
}

static void tp_udelay(uint32_t us)
{
    uint64_t freq = watch_freq ? watch_freq : dbg_freq();
    uint64_t until = dbg_ticks() + (freq * us + 999999ULL) / 1000000ULL;
    while (dbg_ticks() < until)
        __asm__ volatile("yield");
}

static void tp_pin_mode(uint32_t pin, uint32_t mode)
{
    uint32_t reg = 0x300u + (pin / 8u) * 0x10u;
    uint32_t shift = (pin % 8u) * 4u;
    wr32(TP_GPIO_PHYS + reg + 8u, 0xfu << shift);
    wr32(TP_GPIO_PHYS + reg + 4u, mode << shift);
}

static void tp_pin_output(uint32_t pin, int high)
{
    uint32_t bank = (pin / 32u) * 0x10u;
    uint32_t bit = 1u << (pin % 32u);
    wr32(TP_GPIO_PHYS + 0x100u + bank + (high ? 4u : 8u), bit);
    wr32(TP_GPIO_PHYS + bank + 4u, bit);
}

static void tp_pin_input(uint32_t pin)
{
    wr32(TP_GPIO_PHYS + (pin / 32u) * 0x10u + 8u, 1u << (pin % 32u));
}

static int tp_spmi_idle(void)
{
    uint64_t freq = watch_freq ? watch_freq : dbg_freq();
    uint64_t until = dbg_ticks() + freq / 100u;
    for (;;) {
        uint32_t st = mtk_spmi_fsm(rd32(MTK_PMIF_BASE + MTK_PMIF_SW_STA));
        if (st == MTK_SPMI_FSM_IDLE)
            return 1;
        if (st == MTK_SPMI_FSM_WFVLDCLR)
            wr32(MTK_PMIF_BASE + MTK_PMIF_SW_VLDCLR, 1u);
        if (dbg_ticks() > until)
            return 0;
    }
}

static int tp_spmi_write8(uint32_t sid, uint32_t addr, uint8_t value)
{
    if (!tp_spmi_idle())
        return 0;
    wr32(MTK_PMIF_BASE + MTK_PMIF_SW_WDATA, value);
    wr32(MTK_PMIF_BASE + MTK_PMIF_SW_ACC, mtk_spmi_write_word(sid, addr));
    return tp_spmi_idle();
}

static int tp_spi_transfer(const uint8_t *tx, uint8_t *rx, uint32_t length)
{
    uint32_t base = TP_CMD_TXMSBF | TP_CMD_RXMSBF | TP_CMD_FINISH_IE |
                    TP_CMD_PAUSE_IE | TP_CMD_NONIDLE | TP_CMD_TICK3 | TP_CMD_PAUSE_EN;
    uint32_t done = 0;
    int ok = 1;

    wr32(TP_SPI_PHYS + TP_SPI_CMD, base | TP_CMD_RST);
    wr32(TP_SPI_PHYS + TP_SPI_CMD, base);
    (void)rd32(TP_SPI_PHYS + TP_SPI_STATUS0);

    while (done < length) {
        uint32_t piece = length - done > TP_SPI_FIFO ? TP_SPI_FIFO : length - done;
        uint32_t tries = 0;

        wr32(TP_SPI_PHYS + TP_SPI_CFG1, ((piece - 1u) << 16) | 2u);
        for (uint32_t i = 0; i < piece; i += 4u) {
            uint32_t word = 0;
            for (uint32_t j = 0; j < 4u && i + j < piece; j++)
                word |= (uint32_t)tx[done + i + j] << (j * 8u);
            wr32(TP_SPI_PHYS + TP_SPI_TX, word);
        }
        __asm__ volatile("dsb sy" ::: "memory");
        wr32(TP_SPI_PHYS + TP_SPI_CMD, base | (done == 0 ? TP_CMD_ACT : TP_CMD_RESUME));
        while (rd32(TP_SPI_PHYS + TP_SPI_STATUS0) == 0) {
            if (++tries > 2000u) {
                ok = 0;
                break;
            }
            tp_udelay(5u);
        }
        if (!ok)
            break;
        for (uint32_t i = 0; i < piece; i += 4u) {
            uint32_t word = rd32(TP_SPI_PHYS + TP_SPI_RX);
            for (uint32_t j = 0; j < 4u && i + j < piece; j++)
                rx[done + i + j] = (uint8_t)(word >> (j * 8u));
        }
        done += piece;
    }

    wr32(TP_SPI_PHYS + TP_SPI_CMD, base & ~TP_CMD_PAUSE_EN);
    wr32(TP_SPI_PHYS + TP_SPI_CMD, (base & ~TP_CMD_PAUSE_EN) | TP_CMD_RST);
    wr32(TP_SPI_PHYS + TP_SPI_CMD, base & ~TP_CMD_PAUSE_EN);
    return ok;
}

static int tp_ft_read(uint8_t address, uint8_t *data, uint32_t length)
{
    for (int attempt = 0; attempt < 3; attempt++) {
        memset(tp_frame_tx, 0, sizeof(tp_frame_tx));
        uint32_t frame = ft_read_frame(tp_frame_tx, address, length);
        if (tp_spi_transfer(tp_frame_tx, tp_frame_rx, frame) && ft_read_ok(tp_frame_rx, length)) {
            memcpy(data, tp_frame_rx + FT_HEADER, length);
            tp_udelay(150u);
            return 1;
        }
        tp_udelay(150u);
    }
    return 0;
}

static void touch_picker_init(void)
{
    int enable = spmi_read8(TP_SID_MT6368, TP_VTP_ENABLE);
    tp_save_pins();
    tp_old_clock_gated = (rd32(TP_PERI_PHYS + TP_PERI_STA) & TP_SPI2_GATE) != 0;
    tp_enabled_vtp = 0;
    tp_pin_mode(TP_PIN_RESET, 0u);
    tp_pin_output(TP_PIN_RESET, 0);
    tp_pin_mode(TP_PIN_IRQ, 0u);
    tp_pin_input(TP_PIN_IRQ);
    if (enable >= 0 && !(enable & 1))
        tp_enabled_vtp = tp_spmi_write8(TP_SID_MT6368, TP_VTP_ENABLE, (uint8_t)enable | 1u);
    dbg_delay_ms(2u);
    tp_pin_mode(TP_PIN_AVDD, 0u);
    tp_pin_output(TP_PIN_AVDD, 1);
    dbg_delay_ms(10u);
    for (uint32_t pin = TP_PIN_SPI_FIRST; pin < TP_PIN_SPI_FIRST + 4u; pin++)
        tp_pin_mode(pin, 1u);
    wr32(TP_PERI_PHYS + TP_PERI_CLR, TP_SPI2_GATE);
    __asm__ volatile("dsb sy" ::: "memory");
    tp_udelay(10u);
    for (unsigned i = 0; i < sizeof(tp_spi_config) / sizeof(tp_spi_config[0]); i++)
        tp_old_spi[i] = rd32(TP_SPI_PHYS + tp_spi_config[i]);
    wr32(TP_SPI_PHYS + TP_SPI_CFG0, 2u | (2u << 16));
    wr32(TP_SPI_PHYS + TP_SPI_CFG2, TP_SCK_TICKS | (TP_SCK_TICKS << 16));
    wr32(TP_SPI_PHYS + TP_SPI_CFG3, 0u);
    wr32(TP_SPI_PHYS + TP_SPI_PAD, 0u);

    /* Non-blocking reset: FT5672 app starts ~300 ms later while menu renders immediately. */
    tp_pin_output(TP_PIN_RESET, 0);
    dbg_delay_ms(5u);
    tp_pin_output(TP_PIN_RESET, 1);
    tp_ready = 0;
    tp_reset_ticks = dbg_ticks();
    tp_last_probe_ticks = tp_reset_ticks;
}

static int touch_picker_poll(int *finger_down, unsigned *px, unsigned *py)
{
    *finger_down = 0;
    if (!tp_ready) {
        uint64_t freq = watch_freq ? watch_freq : dbg_freq();
        uint64_t now = dbg_ticks();
        if (now - tp_reset_ticks < freq / 10u || now - tp_last_probe_ticks < freq / 20u)
            return 0;
        if (now - tp_reset_ticks > 3u * freq)
            return 0;
        tp_last_probe_ticks = now;
        uint8_t hi = 0, lo = 0;
        if (tp_ft_read(0xa3u, &hi, 1u) && tp_ft_read(0x9fu, &lo, 1u) && hi == 0x56u && lo == 0x72u)
            tp_ready = 1;
        return 0;
    }

    if (!tp_ft_read(0x01u, tp_report_buf, sizeof(tp_report_buf)))
        return 0;
    if (tp_report_buf[1] == 0xffu)
        return 1;

    for (uint32_t i = 0; i < TP_MAX_TOUCHES; i++) {
        struct ft_contact c = ft_parse(ft_report_slot(tp_report_buf, i));
        if (c.id >= TP_MAX_TOUCHES)
            break;
        if (c.event != FT_EVENT_DOWN && c.event != FT_EVENT_CONTACT)
            continue;
        if (c.x >= TP_MAX_X || c.y >= TP_MAX_Y)
            continue;
        *finger_down = 1;
        *px = (unsigned)(((uint64_t)c.x * PANEL_W) / TP_MAX_X);
        *py = (unsigned)(((uint64_t)c.y * PANEL_H) / TP_MAX_Y);
        return 1;
    }
    return 1;
}

static void touch_picker_teardown(int restore_for_android)
{
    uint32_t base = TP_CMD_TXMSBF | TP_CMD_RXMSBF | TP_CMD_FINISH_IE |
                    TP_CMD_PAUSE_IE | TP_CMD_NONIDLE | TP_CMD_TICK3;
    wr32(TP_SPI_PHYS + TP_SPI_CMD, base | TP_CMD_RST);
    wr32(TP_SPI_PHYS + TP_SPI_CMD, base);
    (void)rd32(TP_SPI_PHYS + TP_SPI_STATUS0);
    if (restore_for_android) {
        for (unsigned i = 0; i < sizeof(tp_spi_config) / sizeof(tp_spi_config[0]); i++) {
            uint32_t value = tp_old_spi[i];
            if (tp_spi_config[i] == TP_SPI_CMD)
                value &= ~(TP_CMD_ACT | TP_CMD_RESUME | TP_CMD_RST);
            wr32(TP_SPI_PHYS + tp_spi_config[i], value);
        }
        for (unsigned i = 0; i < sizeof(tp_pins) / sizeof(tp_pins[0]); i++) {
            uint32_t pin = tp_pins[i], bank = (pin / 32u) * 0x10u, bit = 1u << (pin % 32u);
            const struct tp_pin_state *old = &tp_old_pins[i];
            wr32(TP_GPIO_PHYS + 0x100u + bank + (old->value ? 4u : 8u), bit);
            wr32(TP_GPIO_PHYS + bank + (old->output ? 4u : 8u), bit);
            tp_pin_mode(pin, old->mode);
        }
        if (tp_enabled_vtp) {
            int value = spmi_read8(TP_SID_MT6368, TP_VTP_ENABLE);
            if (value >= 0)
                (void)tp_spmi_write8(TP_SID_MT6368, TP_VTP_ENABLE, (uint8_t)value & ~1u);
        }
        if (tp_old_clock_gated)
            wr32(TP_PERI_PHYS + TP_PERI_SET, TP_SPI2_GATE);
    } else {
        tp_pin_output(TP_PIN_RESET, 1);
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

#endif

