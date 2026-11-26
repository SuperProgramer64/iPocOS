/* Scratch range checked against the Poco recovery's RAM and reserved ranges. */
#define BOOT16_SCRATCH 0x50000000ULL
#define BOOT16_TABLE 0x64000u
#define BOOT16_TABLE_ROOM 0x10000u

static uint32_t boot16_crc(const uint8_t *data, size_t bytes)
{
    uint64_t features;
    uint32_t crc = ~0u;
    __asm__ volatile("mrs %0, id_aa64isar0_el1" : "=r"(features));
    if (((features >> 16) & 15) == 1 && ((uintptr_t)data | bytes) % 8 == 0) {
        const uint64_t *words = (const uint64_t *)data;
        for (size_t i = 0; i < bytes / 8; i++) {
            __asm__ volatile(".arch_extension crc\n\tcrc32x %w0, %w0, %1"
                : "+r"(crc) : "r"(words[i]));
        }
        return ~crc;
    }
    uint32_t table[256];
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t value = i;
        for (unsigned bit = 0; bit < 8; bit++)
            value = (value >> 1) ^ (0xedb88320u & (0u - (value & 1)));
        table[i] = value;
    }
    while (bytes--)
        crc = (crc >> 8) ^ table[(crc ^ *data++) & 255];
    return ~crc;
}

static void start_ios16(uint64_t dtb)
{
    const uint8_t *table = (const uint8_t *)LINK_ADDRESS + BOOT16_TABLE;
    const uint8_t *payload = (const uint8_t *)BOOT16_SCRATCH;
    const uint8_t *fdt = (const uint8_t *)dtb;
#ifdef BOOT16_CONFIG_OFFSET
    const uint8_t *config = (const uint8_t *)LINK_ADDRESS + BOOT16_CONFIG_OFFSET;
    uint64_t first = mtkufs_le64(config + 8);
    uint64_t last = mtkufs_le64(config + 16);
    uint32_t size = mtkufs_le32(config + 24);
    uint32_t crc = mtkufs_le32(config + 28);
    /* IPOCOS01 followed by the target partition's first/last LBA, size and CRC. */
    if (mtkufs_le64(config) != 0x3130534f434f5049ULL || !first || first > last ||
        last > 0xffffffffULL || !size || size > 0x7000000u || size % MTKUFS_BLOCK)
        return;
    uint64_t partition_bytes = (last - first + 1) * MTKUFS_BLOCK;
#else
    uint32_t size = BOOT16_SIZE;
    uint32_t crc = BOOT16_CRC;
#ifdef BOOT16_PARTITION_BYTES
    uint64_t partition_bytes = BOOT16_PARTITION_BYTES;
#endif
#endif
    int count = mtkufs_table_check(table, BOOT16_TABLE_ROOM);
    uint64_t end = BOOT16_SCRATCH + size;
    uint32_t fdt_size = be32p(fdt + 4);
    if (count <= 0 || mtkufs_table_size(table) != size ||
        (dtb < end && dtb + fdt_size > BOOT16_SCRATCH))
        return;

#if defined(BOOT16_PARTITION_BYTES) || defined(BOOT16_CONFIG_OFFSET)
    for (int i = 0; i < count; i++) {
        struct mtkufs_extent e = mtkufs_table_row(table, (uint32_t)i);
        if (e.physical >= partition_bytes || e.length > partition_bytes - e.physical)
            return;
    }
#endif
    dbg_puts("\nLoading iOS 16...\n");
    if (!ufs_bringup() || !ufs_device_ready() || !ufs_find_userdata() ||
        !ufs_gear_up(XNU_UFS_GEAR))
        return;
    ufs_dest = BOOT16_SCRATCH;
    if (!ufs_load(table, count))
        return;
    dbg_puts("Verifying iOS 16...\n");
    if (boot16_crc(payload, size) != crc ||
        mtkufs_le32(payload + 0x38) != 0x644d5241u)
        return;
    /* Drain the controller before the original iOS 16 loader brings it up again. */
    if (rd32(UFS_HC_BASE + 0x58) != 0)
        return;
    wr32(UFS_HC_BASE + 0x60, 0);
    wr32(UFS_HC_BASE + 0x34, 0);
    if (ufs_wait(0x34, 1, 0, 100))
        chain_payload(dtb, BOOT16_SCRATCH, size);
}
