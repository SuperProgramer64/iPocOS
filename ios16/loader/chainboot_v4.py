#!/usr/bin/env python3
"""
chainboot_v4.py: Package a bare-metal loader in front of Android kernel into Android Boot Header v4.

Usage:
  python3 chainboot_v4.py <prog.bin> <Image> <out_boot.img> [--uncompressed]
"""
import sys
import struct
import subprocess
from pathlib import Path

CHAIN_OFFSET = 0x40000  # 256 KiB
BOOT_PARTITION_SIZE = 64 * 1024 * 1024  # 64 MiB

def pad(b, n):
    return b + b'\x00' * (-len(b) % n)

def main():
    if len(sys.argv) < 4:
        print("Usage: python3 chainboot_v4.py <prog.bin> <Image> <out_boot.img> [--uncompressed]")
        sys.exit(1)

    prog_path = Path(sys.argv[1])
    image_path = Path(sys.argv[2])
    out_path = Path(sys.argv[3])
    use_lz4 = "--uncompressed" not in sys.argv

    prog = bytearray(prog_path.read_bytes())
    image = image_path.read_bytes()

    assert prog[0x38:0x3c] == b'ARM\x64', f"{prog_path} is not an arm64 binary"
    assert image[0x38:0x3c] == b'ARM\x64', f"{image_path} is not an arm64 Image"
    assert len(prog) <= CHAIN_OFFSET, f"{prog_path} ({len(prog)} bytes) exceeds CHAIN_OFFSET (0x40000)"

    total = CHAIN_OFFSET + len(image)
    # Update prog header: image_size covers the combined blob rounded up to 2MB
    struct.pack_into('<Q', prog, 0x10, (total + 0x1fffff) & ~0x1fffff)
    # Update res3 (0x28): length of Android Image
    struct.pack_into('<Q', prog, 0x28, len(image))

    blob = bytes(prog) + b'\x00' * (CHAIN_OFFSET - len(prog)) + image
    print(f"Combined uncompressed blob: {len(blob)} bytes (prog: {len(prog)}, Image: {len(image)})")

    if use_lz4:
        print("Compressing combined blob with lz4 legacy frame (-l -12)...")
        kernel_data = subprocess.check_output(['/usr/local/bin/lz4', '-l', '-12', '-c'], input=blob)
        print(f"Compressed kernel size: {len(kernel_data)} bytes")
    else:
        kernel_data = blob

    # Android Boot Header v4
    # struct boot_img_hdr_v4:
    # 0x00: magic (8)
    # 0x08: kernel_size (4)
    # 0x0c: ramdisk_size (4)
    # 0x10: os_version (4)
    # 0x14: header_size (4)
    # 0x18: reserved (16)
    # 0x28: header_version (4) = 4
    # 0x2c: cmdline (1536)
    # 0x62c: signature_size (4) = 0
    hdr = bytearray(4096)
    hdr[:8] = b'ANDROID!'
    struct.pack_into('<I', hdr, 0x08, len(kernel_data))
    struct.pack_into('<I', hdr, 0x0c, 0)       # ramdisk_size = 0
    struct.pack_into('<I', hdr, 0x10, 0)       # os_version = 0
    struct.pack_into('<I', hdr, 0x14, 1584)    # header_size = 1584
    struct.pack_into('<I', hdr, 0x28, 4)       # header_version = 4
    struct.pack_into('<I', hdr, 0x2c + 1536, 0) # signature_size = 0

    img = bytes(hdr) + pad(kernel_data, 4096)

    assert len(img) <= BOOT_PARTITION_SIZE, f"Image {len(img)} bytes exceeds partition size {BOOT_PARTITION_SIZE}"
    # Pad to full 64 MiB partition
    img += b'\x00' * (BOOT_PARTITION_SIZE - len(img))

    out_path.write_bytes(img)
    print(f"Wrote {out_path}: {len(img)} bytes (64 MiB). Ready for boot_b!")

if __name__ == '__main__':
    main()
