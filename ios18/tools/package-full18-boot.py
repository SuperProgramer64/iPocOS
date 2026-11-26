#!/usr/bin/env python3
"""
package_xnu_boot.py: Build a complete XNU Boot Image for POCO X6 Pro (duchamp, MT6897)

Layout:
  Offset 0x00000000: duchamp_xnu.bin (bare-metal ARM64 loader)
  Offset 0x00100000 (1 MiB):  hakios-kernel (Mach-O 64-bit Darwin kernel, ~16.9 MB)
  Offset 0x01400000 (20 MiB): md0.apfs (the root RAM disk)
  Then, 16 KiB aligned:       md1.apfs (the second RAM disk, mounted by stage0)
  Then, 2 MiB aligned:        Android's kernel Image, what the loader starts unless XNU is asked for

Compressed with LZ4 legacy frame (-l -12) and packaged in Android Boot Header v4.
Padded to 64 MiB (67,108,864 bytes) matching /dev/block/by-name/boot_b.

  package_xnu_boot.py [OUT_IMG [MD0 [MD1 [IMAGE [EXTENTS]]]]]   EXTENTS: tools/duchamp_extents.py's table, for the UFS. default: the user-space test (mkminiroot.py), boot_a's kernel

Writes the candidate next to the images that have been on the phone and never over them, so that
they can always be told apart.
"""
import os
import shutil
import sys
import struct
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
LOADER_BIN = Path(os.environ.get("HAKIOS_LOADER", str(HERE / "duchamp_xnu.bin")))   # another loader build (boot-args), e.g. duchamp_xnu.trial40.bin
# HAKIOS_KERNEL: a kernel built elsewhere, so that the shared tree's hakios-kernel is left as it is
KERNEL_BIN = Path(os.environ.get("HAKIOS_KERNEL", "/path/to/hakios-build-tools/hakios-kernel"))
OUT_IMG = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / "xnu_boot_b-userland.img"
MD0_BIN = Path(sys.argv[2]) if len(sys.argv) > 2 else HERE / "miniroot/md0.apfs"
MD1_BIN = Path(sys.argv[3]) if len(sys.argv) > 3 else HERE / "miniroot/md1.apfs"
ANDROID_IMAGE = Path(sys.argv[4]) if len(sys.argv) > 4 else HERE.parent / "private/duchamp-first-scan/Image"
EXTENTS = Path(sys.argv[5]) if len(sys.argv) > 5 else None
EXTENTS_OFFSET = 0x60000     # duchamp_xnu.c, UFS_TABLE_OFFSET
EXTENTS_ROOM = 0x9fff0
VAR_EXTENTS = Path(sys.argv[6]) if len(sys.argv) > 6 else None   # the table of /data/xnu/var.hfs, the data volume
VAR_TABLE_RECORD = 0xffff0   # duchamp_xnu.c, VAR_TABLE_RECORD: magic, size, offset in the image. The table itself lies behind md1

KERNEL_OFFSET = 0x00100000   # 1 MiB
RAMDISK_OFFSET = 0x01400000  # 20 MiB
RAMDISK_ALIGN = 0x4000       # duchamp_layout.h
BOOT_PARTITION_SIZE = 64 * 1024 * 1024  # 64 MiB

def pad(b, n):
    return b + b'\x00' * (-len(b) % n)

def main():
    loader_data = bytearray(LOADER_BIN.read_bytes())
    kernel_data = KERNEL_BIN.read_bytes()
    md0_data = MD0_BIN.read_bytes()
    md1_data = MD1_BIN.read_bytes()
    android = ANDROID_IMAGE.read_bytes()
    assert android[0x38:0x3c] == b'ARM\x64', f"{ANDROID_IMAGE} is not an arm64 Image"
    assert struct.unpack_from('<Q', android, 8)[0] == 0, "Android's kernel wants a text_offset: the loader assumes 0"

    print(f"Loader size:  {len(loader_data)} bytes")
    print(f"Kernel size:  {len(kernel_data)} bytes")
    print(f"md0 size:     {len(md0_data)} bytes")
    print(f"md1 size:     {len(md1_data)} bytes")

    assert len(loader_data) <= KERNEL_OFFSET, f"Loader exceeds KERNEL_OFFSET ({len(loader_data)} > {KERNEL_OFFSET})"
    assert len(kernel_data) <= (RAMDISK_OFFSET - KERNEL_OFFSET), f"Kernel exceeds RAMDISK_OFFSET ({len(kernel_data)})"

    # Update loader ARM64 Image header
    md1_at = RAMDISK_OFFSET + ((len(md0_data) + RAMDISK_ALIGN - 1) & ~(RAMDISK_ALIGN - 1))
    var_table = VAR_EXTENTS.read_bytes() if VAR_EXTENTS else b''
    assert not var_table or var_table[:4] == b'XTBL', f"{VAR_EXTENTS} is not an extent table"
    var_table_at = (md1_at + len(md1_data) + RAMDISK_ALIGN - 1) & ~(RAMDISK_ALIGN - 1)
    android_at = (var_table_at + len(var_table) + 0x1fffff) & ~0x1fffff
    total_uncompressed = android_at + len(android)
    assert 0x40000000 + total_uncompressed < 0x47000000, "the blob reaches the stub's address (duchamp_xnu.c, CHAIN_STUB_PA)"
    # image_size covers the entire blob rounded up to 2MB
    rounded_size = (total_uncompressed + 0x1fffff) & ~0x1fffff
    struct.pack_into('<Q', loader_data, 0x10, rounded_size)
    # res2: where Android's kernel is (boot_choice.h)
    struct.pack_into('<Q', loader_data, 0x20, len(android) << 32 | android_at)
    # res3, res4: the two disks' sizes, for the loader and the device tree's memory-map
    struct.pack_into('<Q', loader_data, 0x28, len(md0_data))
    struct.pack_into('<Q', loader_data, 0x30, len(md1_data))

    # Assemble uncompressed combined blob
    blob = bytearray(total_uncompressed)
    blob[:len(loader_data)] = loader_data
    if EXTENTS:
        table = EXTENTS.read_bytes()
        assert table[:4] == b'XTBL' and len(table) <= EXTENTS_ROOM, f"{EXTENTS} is not an extent table that fits"
        assert len(loader_data) <= EXTENTS_OFFSET, "the loader reaches the extent table"
        blob[EXTENTS_OFFSET:EXTENTS_OFFSET + len(table)] = table
    blob[KERNEL_OFFSET:KERNEL_OFFSET + len(kernel_data)] = kernel_data
    blob[RAMDISK_OFFSET:RAMDISK_OFFSET + len(md0_data)] = md0_data
    blob[md1_at:md1_at + len(md1_data)] = md1_data
    if var_table:
        blob[var_table_at:var_table_at + len(var_table)] = var_table
        struct.pack_into('<4sIQ', blob, VAR_TABLE_RECORD, b'VTBL', len(var_table), var_table_at)
    blob[android_at:android_at + len(android)] = android

    print(f"Total uncompressed blob: {len(blob)} bytes ({len(blob) / 1024 / 1024:.2f} MiB)")

    print("Compressing combined blob with LZ4 legacy frame (-l -12)...")
    compressed = subprocess.check_output([os.environ.get('LZ4') or shutil.which('lz4') or 'lz4', '-l', '-12', '-c'], input=bytes(blob))
    print(f"Compressed kernel size: {len(compressed)} bytes ({len(compressed) / 1024 / 1024:.2f} MiB)")

    # Construct Android Boot Header v4
    hdr = bytearray(4096)
    hdr[:8] = b'ANDROID!'
    struct.pack_into('<I', hdr, 0x08, len(compressed))  # kernel_size
    struct.pack_into('<I', hdr, 0x0c, 0)                # ramdisk_size = 0
    struct.pack_into('<I', hdr, 0x10, 0)                # os_version = 0
    struct.pack_into('<I', hdr, 0x14, 1584)             # header_size = 1584
    struct.pack_into('<I', hdr, 0x28, 4)                # header_version = 4
    struct.pack_into('<I', hdr, 0x2c + 1536, 0)          # signature_size = 0

    img = bytes(hdr) + pad(compressed, 4096)
    assert len(img) <= BOOT_PARTITION_SIZE, f"Image {len(img)} exceeds partition size {BOOT_PARTITION_SIZE}"

    # Pad to full partition size (64 MiB)
    img += b'\x00' * (BOOT_PARTITION_SIZE - len(img))

    with OUT_IMG.open("xb") as output:
        output.write(img)
    print(f"Successfully generated {OUT_IMG}: {len(img)} bytes (64 MiB)!")

if __name__ == '__main__':
    main()
