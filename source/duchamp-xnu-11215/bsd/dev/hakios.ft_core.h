/*
 * The FT3683 on the POCO X6 Pro, the part with no hardware in it: frames, their checks, coordinates. Pure C, run on the Mac
 * by the phone's tests/test_ft_core.py. Framing as hakios.goodix.c has it for the FT3680, the same vendor driver's family.
 */
#ifndef HAKIOS_FT_CORE_H
#define HAKIOS_FT_CORE_H

#include <stdint.h>
#ifndef KERNEL
#include <stddef.h>
#endif

#define FT_HEADER       7u
#define FT_READ_CTRL    0xa0u
#define FT_WRITE_CTRL   0x00u
#define FT_STATUS_BAD   0xa0u   /* in the answer's byte 3: bit 7 busy, bit 5 CRC error */

static inline uint16_t
ft_crc16(const uint8_t *data, uint32_t length)
{
	uint16_t crc = 0xffff;

	for (uint32_t i = 0; i < length; i++) {
		crc ^= data[i];
		for (int bit = 0; bit < 8; bit++) {
			crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0x8408) : (uint16_t)(crc >> 1);
		}
	}
	return crc;
}

/* The whole frame's length; the buffer must hold it, and be zero behind the header. */
static inline uint32_t
ft_read_frame(uint8_t *tx, uint8_t address, uint32_t length)
{
	tx[0] = address;
	tx[1] = FT_READ_CTRL;
	tx[2] = (uint8_t)(length >> 8);
	tx[3] = (uint8_t)length;
	return FT_HEADER + length + 2;
}

static inline uint32_t
ft_write_frame(uint8_t *tx, uint8_t address, const uint8_t *data, uint32_t length)
{
	tx[0] = address;
	tx[1] = FT_WRITE_CTRL;
	tx[2] = (uint8_t)(length >> 8);
	tx[3] = (uint8_t)length;
	if (length == 0) {
		return 4;
	}
	for (uint32_t i = 0; i < length; i++) {
		tx[FT_HEADER + i] = data[i];
	}
	return FT_HEADER + length;
}

static inline int
ft_read_ok(const uint8_t *rx, uint32_t length)
{
	uint16_t received = (uint16_t)(rx[FT_HEADER + length] | rx[FT_HEADER + length + 1] << 8);

	return !(rx[3] & FT_STATUS_BAD) && ft_crc16(rx + FT_HEADER, length) == received;
}

/* Panel units to 0..65535 of the screen XNU was given, which starts `skip` rows down the panel. */
static inline uint32_t
ft_screen_y(uint32_t y, uint32_t max_y, uint32_t rows, uint32_t skip)
{
	uint64_t row_units = (uint64_t)y * rows;        /* row * max_y */
	uint64_t skipped = (uint64_t)skip * max_y;
	uint64_t span = (uint64_t)(rows - skip) * max_y - rows;

	if (y >= max_y - 1) {
		return 65535;
	}
	if (row_units <= skipped) {
		return 0;
	}
	row_units -= skipped;
	return row_units >= span ? 65535 : (uint32_t)(row_units * 65535 / span);
}

static inline uint32_t
ft_screen_x(uint32_t x, uint32_t max_x)
{
	return x >= max_x - 1 ? 65535 : (uint32_t)((uint64_t)x * 65535 / (max_x - 1));
}

struct ft_contact {
	uint32_t id, event, x, y;
};

#define FT_EVENT_DOWN    0u
#define FT_EVENT_UP      1u
#define FT_EVENT_CONTACT 2u

/*
 * This chip's report (FT5672, firmware 0x29), measured: a byte of gesture, a byte of type and count (0x2N, N contacts), two of
 * 0xff, then EIGHT bytes a finger: the six parsed below and two more (0x16 0x21 in every frame seen). Not the two-byte head of
 * the FT3680 this driver's framing comes from. (Six were taken until 15 Nov, from one finger, whose slot starts at the same
 * place: every finger after the first was read eight bytes short of its own -- a wrong id and a wrong place, the screen going
 * wild with two fingers or a flat one. Raw frames with two and three fingers, gpu112-touch-live.)
 */
#define FT_REPORT_HEAD   4u
#define FT_SLOT_BYTES    8u

static inline const uint8_t *
ft_report_slot(const uint8_t *report, uint32_t slot)
{
	return report + FT_REPORT_HEAD + FT_SLOT_BYTES * slot;
}

static inline struct ft_contact
ft_parse(const uint8_t *touch)
{
	struct ft_contact c;

	c.id = (touch[2] >> 4) & 0x0fu;
	c.event = (touch[0] >> 6) & 3u;
	/* 16 bits an axis, as Linux's range says (19520 x 43392): the fifth byte holds the low four of each */
	c.x = ((uint32_t)(touch[0] & 0x0f) << 12) | ((uint32_t)touch[1] << 4) | ((uint32_t)touch[4] >> 4);
	c.y = ((uint32_t)(touch[2] & 0x0f) << 12) | ((uint32_t)touch[3] << 4) | ((uint32_t)touch[4] & 0x0f);
	return c;
}

#endif /* HAKIOS_FT_CORE_H */
