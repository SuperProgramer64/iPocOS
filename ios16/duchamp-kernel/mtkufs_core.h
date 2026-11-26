/*
 * The UFS driver of the POCO X6 Pro (MT6897, /soc/ufshci@112b0000), the part with no hardware in it:
 * what may be sent, whether the host can be taken, where a partition is. Pure C, run on the Mac by
 * tests/test_mtkufs_core.py; the kernel's file only adds registers and memory.
 *
 * READ ONLY BY CONSTRUCTION, as hakios.ufshc.c and the A32's eMMC driver are. The unit that holds `userdata`
 * also holds nvram, proinfo and seccfg, which cannot be made again. Every command passes
 * mtkufs_permitted() before it goes in a slot; there is no write in this file to enable by accident.
 *
 * What was measured on the phone, 6 November 2026: LK leaves this host OFF (HCE 0), unlike Viva's, so the loader does
 * the whole bring-up (duchamp-loader/duchamp_xnu.c, ufs_bringup, ufs_gear_up). The legacy doorbell works with MCQ off,
 * HS-G5 x2 holds with no voltage touched: 2153 MiB/s. mtkufs_host_check is for a driver that takes a running host.
 */
#ifndef MTKUFS_CORE_H
#define MTKUFS_CORE_H

#include <stdint.h>
#include <stddef.h>

enum { MTKUFS_DIR_NONE = 0, MTKUFS_DIR_IN = 1, MTKUFS_DIR_OUT = 2 };

/* What is ever allowed: the operation, its direction, and a unit in the mask. Nothing else. */
static inline int mtkufs_permitted(uint8_t op, int direction, int write_flag, uint32_t lun, uint32_t lun_mask)
{
	int wanted;

	switch (op) {
	case 0x28: /* READ(10) */
	case 0x88: /* READ(16) */
	case 0x12: /* INQUIRY */
	case 0x25: /* READ CAPACITY(10) */
	case 0x9e: /* READ CAPACITY(16) */
	case 0x03: /* REQUEST SENSE */
		wanted = MTKUFS_DIR_IN;
		break;
	case 0x00: /* TEST UNIT READY */
		wanted = MTKUFS_DIR_NONE;
		break;
	default:
		return 0;
	}
	if (direction != wanted || write_flag) {
		return 0;
	}
	/* never a well known unit (RPMB, BOOT, REPORT LUNS: bit 7), only those asked for */
	return lun < 8 && (lun_mask & (1u << lun)) != 0;
}

static inline void mtkufs_cdb_read10(uint8_t cdb[16], uint32_t lba, uint16_t blocks)
{
	for (int i = 0; i < 16; i++) {
		cdb[i] = 0;
	}
	cdb[0] = 0x28;
	cdb[2] = (uint8_t)(lba >> 24);
	cdb[3] = (uint8_t)(lba >> 16);
	cdb[4] = (uint8_t)(lba >> 8);
	cdb[5] = (uint8_t)lba;
	cdb[7] = (uint8_t)(blocks >> 8);
	cdb[8] = (uint8_t)blocks;
}

/* Why the host cannot be taken as LK left it; 0 if it can. Nothing here touches it. */
enum {
	MTKUFS_HOST_OK = 0,
	MTKUFS_HOST_NOT_ANSWERING,
	MTKUFS_HOST_DISABLED,
	MTKUFS_HOST_NO_DEVICE,
	MTKUFS_HOST_LIST_NOT_READY,
	MTKUFS_HOST_MCQ,
	MTKUFS_HOST_BUSY,
	MTKUFS_HOST_LIST_STOPPED,
};

static inline int mtkufs_host_check(uint32_t cap, uint32_t hcs, uint32_t hce, uint32_t mem_cfg, uint32_t dbr, uint32_t rsr)
{
	if (cap == 0 || cap == 0xffffffffu) {
		return MTKUFS_HOST_NOT_ANSWERING;
	}
	if (!(hce & 1)) {
		return MTKUFS_HOST_DISABLED;
	}
	if (!(hcs & 1)) {           /* HCS.DP */
		return MTKUFS_HOST_NO_DEVICE;
	}
	if (!(hcs & 2)) {           /* HCS.UTRLRDY */
		return MTKUFS_HOST_LIST_NOT_READY;
	}
	if (mem_cfg & 1) {          /* REG_UFS_MEM_CFG.MCQ */
		return MTKUFS_HOST_MCQ;
	}
	if (dbr != 0) {
		return MTKUFS_HOST_BUSY;
	}
	if (!(rsr & 1)) {
		return MTKUFS_HOST_LIST_STOPPED;
	}
	return MTKUFS_HOST_OK;
}

static inline uint32_t mtkufs_crc32(const uint8_t *data, size_t length)
{
	uint32_t crc = 0xffffffffu;

	for (size_t i = 0; i < length; i++) {
		crc ^= data[i];
		for (int bit = 0; bit < 8; bit++) {
			crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
		}
	}
	return ~crc;
}

static inline uint32_t mtkufs_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline uint64_t mtkufs_le64(const uint8_t *p)
{
	return (uint64_t)mtkufs_le32(p) | (uint64_t)mtkufs_le32(p + 4) << 32;
}

#define MTKUFS_GPT_NAME_CHARS 36

/*
 * A partition by name in a GPT. `gpt` starts at the header (LBA 1), and holds what follows it as it
 * lies on the unit. Both CRCs must hold: a table that is not believed finds nothing, and the
 * caller reads nothing on its word. 0 and the partition's first and last blocks, or -1.
 */
static inline int mtkufs_gpt_find(const uint8_t *gpt, size_t length, uint32_t block, const char *name,
    uint64_t *first, uint64_t *last)
{
	static const char signature[8] = { 'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T' };
	uint8_t header[512];
	uint32_t header_size, stored, count, entry_size;
	uint64_t entries_lba, entries_at, entries_bytes;

	if (length < 92) {
		return -1;
	}
	for (int i = 0; i < 8; i++) {
		if (gpt[i] != (uint8_t)signature[i]) {
			return -1;
		}
	}
	header_size = mtkufs_le32(gpt + 12);
	if (header_size < 92 || header_size > sizeof(header) || header_size > length) {
		return -1;
	}
	for (uint32_t i = 0; i < header_size; i++) {
		header[i] = gpt[i];
	}
	stored = mtkufs_le32(header + 16);
	header[16] = header[17] = header[18] = header[19] = 0;
	if (mtkufs_crc32(header, header_size) != stored) {
		return -1;
	}
	entries_lba = mtkufs_le64(gpt + 72);
	count = mtkufs_le32(gpt + 80);
	entry_size = mtkufs_le32(gpt + 84);
	if (entries_lba < 2 || entry_size < 128 || entry_size > 4096 || count == 0 || count > 4096) {
		return -1;
	}
	entries_at = (entries_lba - 1) * block;
	entries_bytes = (uint64_t)count * entry_size;
	if (entries_at > length || entries_bytes > length - entries_at) {
		return -1;
	}
	if (mtkufs_crc32(gpt + entries_at, (size_t)entries_bytes) != mtkufs_le32(gpt + 88)) {
		return -1;
	}
	for (uint32_t index = 0; index < count; index++) {
		const uint8_t *entry = gpt + entries_at + (uint64_t)index * entry_size;
		int chars = 0;

		while (chars < MTKUFS_GPT_NAME_CHARS && name[chars] != 0 &&
		    entry[56 + chars * 2] == (uint8_t)name[chars] && entry[57 + chars * 2] == 0) {
			chars++;
		}
		if (name[chars] != 0) {
			continue;
		}
		/* the whole name, not the start of a longer one */
		if (chars < MTKUFS_GPT_NAME_CHARS && (entry[56 + chars * 2] != 0 || entry[57 + chars * 2] != 0)) {
			continue;
		}
		*first = mtkufs_le64(entry + 32);
		*last = mtkufs_le64(entry + 40);
		return *first != 0 && *first <= *last ? 0 : -1;
	}
	return -1;
}

/* ---- what the host and the device read: UFSHCI's request descriptor and JESD220's UPIUs ---- */

#define MTKUFS_BLOCK          4096u
#define MTKUFS_UPIU_SIZE      512u     /* the command's and the response's room in the command descriptor */
#define MTKUFS_PRDT_OFFSET    (2u * MTKUFS_UPIU_SIZE)
#define MTKUFS_PRDT_MAX_BYTES 0x40000u /* one scatter entry, 18 bits of size */

static inline void mtkufs_put32(uint8_t *to, uint32_t value)
{
	to[0] = (uint8_t)value;
	to[1] = (uint8_t)(value >> 8);
	to[2] = (uint8_t)(value >> 16);
	to[3] = (uint8_t)(value >> 24);
}

static inline void mtkufs_zero(uint8_t *to, size_t length)
{
	for (size_t i = 0; i < length; i++) {
		to[i] = 0;
	}
}

/* No interrupt: this polls. OCS stays 0xf until the host has answered. */
static inline void mtkufs_utrd_fill(uint8_t utrd[32], uint64_t ucd_pa, int direction, uint32_t prdt_entries)
{
	uint32_t dd = direction == MTKUFS_DIR_IN ? 0x04000000u : direction == MTKUFS_DIR_OUT ? 0x02000000u : 0;

	mtkufs_zero(utrd, 32);
	mtkufs_put32(utrd, 1u << 28 | dd);
	mtkufs_put32(utrd + 8, 0xfu);
	mtkufs_put32(utrd + 16, (uint32_t)ucd_pa);
	mtkufs_put32(utrd + 20, (uint32_t)(ucd_pa >> 32));
	mtkufs_put32(utrd + 24, (MTKUFS_UPIU_SIZE >> 2) | (MTKUFS_UPIU_SIZE >> 2) << 16);
	mtkufs_put32(utrd + 28, prdt_entries | (MTKUFS_PRDT_OFFSET >> 2) << 16);
}

static inline void mtkufs_upiu_nop(uint8_t *upiu, uint8_t tag)
{
	mtkufs_zero(upiu, 32);
	upiu[3] = tag;
}

#define MTKUFS_FLAG_DEVICE_INIT 1u

/*
 * The one flag this driver ever touches: it starts the device's own initialisation and it clears by itself.
 * There is no general query here to reach any other flag, attribute or descriptor with.
 */
static inline void mtkufs_upiu_set_device_init(uint8_t *upiu, uint8_t tag)
{
	mtkufs_zero(upiu, 32);
	upiu[0] = 0x16;
	upiu[3] = tag;
	upiu[5] = 0x81;
	upiu[12] = 6;
	upiu[13] = MTKUFS_FLAG_DEVICE_INIT;
}

static inline void mtkufs_upiu_read_device_init(uint8_t *upiu, uint8_t tag)
{
	mtkufs_zero(upiu, 32);
	upiu[0] = 0x16;
	upiu[3] = tag;
	upiu[5] = 0x01;
	upiu[12] = 5;
	upiu[13] = MTKUFS_FLAG_DEVICE_INIT;
}

/* The flag's value in a query's answer, or -1 if the device refused the query. */
static inline int mtkufs_query_flag(const uint8_t *response)
{
	return response[6] == 0 ? response[23] & 1 : -1;
}

/* A SCSI command, only if mtkufs_permitted() says so: -1 and nothing built otherwise. */
static inline int mtkufs_upiu_command(uint8_t *upiu, uint32_t lun, uint8_t tag, const uint8_t cdb[16], int direction,
    uint32_t bytes, uint32_t lun_mask)
{
	if (!mtkufs_permitted(cdb[0], direction, 0, lun, lun_mask)) {
		return -1;
	}
	mtkufs_zero(upiu, 32);
	upiu[0] = 0x01;
	upiu[1] = direction == MTKUFS_DIR_IN ? 0x40 : 0;
	upiu[2] = (uint8_t)lun;
	upiu[3] = tag;
	upiu[12] = (uint8_t)(bytes >> 24);
	upiu[13] = (uint8_t)(bytes >> 16);
	upiu[14] = (uint8_t)(bytes >> 8);
	upiu[15] = (uint8_t)bytes;
	for (int i = 0; i < 16; i++) {
		upiu[16 + i] = cdb[i];
	}
	return 0;
}

/* The scatter list for one physically continuous buffer: how many entries, or -1 if it does not fit. */
static inline int mtkufs_prdt_fill(uint8_t *prdt, uint32_t max_entries, uint64_t pa, uint64_t bytes)
{
	uint32_t entries = 0;

	if (bytes == 0 || bytes > (uint64_t)max_entries * MTKUFS_PRDT_MAX_BYTES) {
		return -1;
	}
	while (bytes) {
		uint32_t piece = bytes > MTKUFS_PRDT_MAX_BYTES ? MTKUFS_PRDT_MAX_BYTES : (uint32_t)bytes;
		uint8_t *row = prdt + entries * 16u;

		mtkufs_put32(row, (uint32_t)pa);
		mtkufs_put32(row + 4, (uint32_t)(pa >> 32));
		mtkufs_put32(row + 8, 0);
		mtkufs_put32(row + 12, piece - 1);
		pa += piece;
		bytes -= piece;
		entries++;
	}
	return (int)entries;
}

/* SCSI status of a response UPIU (0 is good), or -1 if it is no such answer or the target failed. */
static inline int mtkufs_response_status(const uint8_t *response)
{
	if (response[0] != 0x21 || (response[6] != 0 && response[7] == 0)) {
		return -1;
	}
	return response[7];
}

/* The gear to ask for: what is wanted, if the link says it can. */
static inline uint32_t mtkufs_pick_gear(uint32_t link_max, uint32_t wanted)
{
	if (link_max == 0) {
		return 1;
	}
	return wanted < link_max ? wanted : link_max;
}

/* PA_TXHSADAPTTYPE: 1 initial, 3 none. Below gear 4 there is no adaptation. */
static inline uint32_t mtkufs_adapt(uint32_t gear)
{
	return gear >= 4 ? 1u : 3u;
}

/* ---- a file by its blocks: what tools/duchamp_extents.py writes behind the loader ---- */

#define MTKUFS_TABLE_MAGIC 0x4c425458u /* "XTBL" */
#define MTKUFS_TABLE_HEAD  16u
#define MTKUFS_TABLE_ROW   32u

struct mtkufs_extent {
	uint64_t logical, physical, length;
	uint32_t crc;
};

static inline uint64_t mtkufs_table_size(const uint8_t *table)
{
	return mtkufs_le64(table + 8);
}

static inline struct mtkufs_extent mtkufs_table_row(const uint8_t *table, uint32_t index)
{
	const uint8_t *row = table + MTKUFS_TABLE_HEAD + index * MTKUFS_TABLE_ROW;
	struct mtkufs_extent e;

	e.logical = mtkufs_le64(row);
	e.physical = mtkufs_le64(row + 8);
	e.length = mtkufs_le64(row + 16);
	e.crc = mtkufs_le32(row + 24);
	return e;
}

/* How many rows, or -1: every row on a block boundary, no holes, the rows adding up to the size. */
static inline int mtkufs_table_check(const uint8_t *table, size_t room)
{
	uint32_t count;
	uint64_t at = 0;

	if (room < MTKUFS_TABLE_HEAD || mtkufs_le32(table) != MTKUFS_TABLE_MAGIC) {
		return -1;
	}
	count = mtkufs_le32(table + 4);
	if (count == 0 || count > (room - MTKUFS_TABLE_HEAD) / MTKUFS_TABLE_ROW) {
		return -1;
	}
	for (uint32_t i = 0; i < count; i++) {
		struct mtkufs_extent e = mtkufs_table_row(table, i);

		if (e.logical != at || e.length == 0 || (e.physical | e.length) % MTKUFS_BLOCK != 0) {
			return -1;
		}
		at += e.length;
	}
	return at == mtkufs_table_size(table) ? (int)count : -1;
}

/*
 * The next READ(10) of an extent: its unit block and how many, moving *done on. physical is a byte offset in the
 * partition, as FIEMAP gives it. 0 when the extent has been read.
 */
static inline int mtkufs_next_chunk(uint64_t physical, uint64_t length, uint64_t part_first, uint32_t max_bytes,
    uint64_t *done, uint32_t *lba, uint32_t *blocks)
{
	uint64_t left = length - *done;
	uint64_t piece = left > max_bytes ? max_bytes : left;

	if (left == 0) {
		return 0;
	}
	*lba = (uint32_t)(part_first + (physical + *done) / MTKUFS_BLOCK);
	*blocks = (uint32_t)(piece / MTKUFS_BLOCK);
	*done += piece;
	return 1;
}

/* ---- writing, and only into one file: the kernel's data volume ---- */

/*
 * A piece of the file at byte `at`: its block on the unit, and how many blocks lie together there, up to what was
 * asked. -1 if it is not on a block or runs out of the file. There is no other way to a block number for a write.
 */
static inline int mtkufs_map(const uint8_t *table, uint32_t count, uint64_t part_first, uint64_t at, uint64_t length,
    uint32_t *lba, uint32_t *blocks)
{
	if (length == 0 || (at | length) % MTKUFS_BLOCK != 0 || at >= mtkufs_table_size(table)) {
		return -1;
	}
	/* the rows are in order (mtkufs_table_check): a volume of many gigabytes has tens of thousands of them */
	for (uint32_t low = 0, high = count; low < high;) {
		uint32_t middle = low + (high - low) / 2;
		struct mtkufs_extent e = mtkufs_table_row(table, middle);

		if (at < e.logical) {
			high = middle;
		} else if (at >= e.logical + e.length) {
			low = middle + 1;
		} else {
			uint64_t left = e.logical + e.length - at;

			*lba = (uint32_t)(part_first + (e.physical + (at - e.logical)) / MTKUFS_BLOCK);
			*blocks = (uint32_t)((length < left ? length : left) / MTKUFS_BLOCK);
			return 0;
		}
	}
	return -1;
}

static inline int mtkufs_upiu_write(uint8_t *upiu, uint32_t lun, uint8_t tag, uint32_t lba, uint16_t blocks, uint32_t lun_mask)
{
	uint32_t bytes = (uint32_t)blocks * MTKUFS_BLOCK;

	if (lun >= 8 || !(lun_mask & (1u << lun))) {
		return -1;
	}
	mtkufs_zero(upiu, 32);
	upiu[0] = 0x01;
	upiu[1] = 0x20;
	upiu[2] = (uint8_t)lun;
	upiu[3] = tag;
	upiu[12] = (uint8_t)(bytes >> 24);
	upiu[13] = (uint8_t)(bytes >> 16);
	upiu[14] = (uint8_t)(bytes >> 8);
	upiu[15] = (uint8_t)bytes;
	upiu[16] = 0x2a;
	upiu[18] = (uint8_t)(lba >> 24);
	upiu[19] = (uint8_t)(lba >> 16);
	upiu[20] = (uint8_t)(lba >> 8);
	upiu[21] = (uint8_t)lba;
	upiu[23] = (uint8_t)(blocks >> 8);
	upiu[24] = (uint8_t)blocks;
	return 0;
}

/* SYNCHRONIZE CACHE(10) of the whole unit: what a journal waits for. Writes nothing of its own. */
static inline int mtkufs_upiu_sync(uint8_t *upiu, uint32_t lun, uint8_t tag, uint32_t lun_mask)
{
	if (lun >= 8 || !(lun_mask & (1u << lun))) {
		return -1;
	}
	mtkufs_zero(upiu, 32);
	upiu[0] = 0x01;
	upiu[2] = (uint8_t)lun;
	upiu[3] = tag;
	upiu[16] = 0x35;
	return 0;
}

/* The data volume's last block: tools/duchamp_var_volume.py writes it, and the driver reads it before anything else. */
#define MTKUFS_VAR_MARKER "HAKIOS-VAR-0001\0"

static inline int mtkufs_var_marker_ok(const uint8_t *block, const uint8_t *table, size_t table_bytes)
{
	static const char marker[16] = MTKUFS_VAR_MARKER;

	for (int i = 0; i < 16; i++) {
		if (block[i] != (uint8_t)marker[i]) {
			return 0;
		}
	}
	return mtkufs_le32(block + 16) == mtkufs_crc32(table, table_bytes);
}

#endif /* MTKUFS_CORE_H */
