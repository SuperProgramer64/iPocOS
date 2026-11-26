#!/usr/bin/env python3
"""Bind the public iPocOS selector to a local Android boot and iOS 16 map."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import zlib

BLOCK = 4096
PARTITION_BYTES = 64 << 20
KERNEL_LOAD_ALIGNMENT = 2 << 20
CONFIG_OFFSET = 0x63000
TABLE_OFFSET = 0x64000
SPRITE_OFFSET = 0x78000
FONT_OFFSET = 0x88000
MAGIC = b"IPOCOS01"
CONFIG = struct.Struct("<8sQQII")
EXTENT = struct.Struct("<4sIQQQQII")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def unpack(path, lz4):
    require(path.is_file() and path.stat().st_size == PARTITION_BYTES,
            "Expected a 64 MiB Duchamp boot partition dump.")
    image = path.read_bytes()
    require(image[:8] == b"ANDROID!", "Expected an Android boot image.")
    kernel_len, ramdisk_len = struct.unpack_from("<II", image, 8)
    version = struct.unpack_from("<I", image, 40)[0]
    signature = struct.unpack_from("<I", image, 1580)[0]
    require(version == 4 and not ramdisk_len and not signature
            and 0 < kernel_len <= PARTITION_BYTES - BLOCK,
            "Unsupported boot header or payload layout.")
    kernel = subprocess.check_output([lz4, "-dc"], input=image[BLOCK:BLOCK + kernel_len])
    require(kernel[56:60] == b"ARMd" and struct.unpack_from("<Q", kernel, 8)[0] == 0,
            "Unsupported AArch64 kernel header.")
    return image, kernel


def wrap(stock, blob, lz4):
    compressed = subprocess.check_output([lz4, "-l", "-12", "-c"], input=blob)
    require(len(compressed) <= PARTITION_BYTES - BLOCK, "Boot image does not fit.")
    require(subprocess.check_output([lz4, "-dc"], input=compressed) == blob,
            "Boot image failed readback.")
    header = bytearray(stock[:BLOCK])
    struct.pack_into("<I", header, 8, len(compressed))
    return (header + compressed).ljust(PARTITION_BYTES, b"\0")


def make_template(loader, sprite, font):
    require(loader[56:60] == b"ARMd" and len(loader) < 0x60000,
            "Unexpected selector loader layout.")
    require(SPRITE_OFFSET + len(sprite) <= FONT_OFFSET
            and FONT_OFFSET + len(font) < KERNEL_LOAD_ALIGNMENT,
            "Selector assets overlap or exceed the reserved space.")
    prefix = bytearray(KERNEL_LOAD_ALIGNMENT)
    prefix[:len(loader)] = loader
    prefix[CONFIG_OFFSET:CONFIG_OFFSET + len(MAGIC)] = MAGIC
    prefix[SPRITE_OFFSET:SPRITE_OFFSET + len(sprite)] = sprite
    prefix[FONT_OFFSET:FONT_OFFSET + len(font)] = font
    return bytes(prefix)


def bind(template, kernel, stage, table, payload):
    offset = KERNEL_LOAD_ALIGNMENT
    require(len(template) == offset and template[56:60] == b"ARMd"
            and CONFIG.unpack_from(template, CONFIG_OFFSET) == (MAGIC, 0, 0, 0, 0)
            and not any(template[TABLE_OFFSET:TABLE_OFFSET + 0x10000]),
            "Expected an unbound selector template.")
    first, last = stage["partition_first_lba"], stage["partition_last_lba"]
    require(stage["partition"] == "hakios16" and 0 < first <= last <= 0xffffffff,
            "Invalid hakios16 partition boundaries.")
    size, crc = stage["size"], stage["crc32"]
    require(0 < size <= 0x7000000 and size % BLOCK == 0 and len(payload) == size
            and payload[56:60] == b"ARMd" and sha(payload) == stage["sha256"]
            and zlib.crc32(payload) == crc, "Invalid iOS 16 boot payload.")
    physical = stage["boot_offset_bytes"]
    require(stage["extents"] == 1 and 0 < physical and physical % BLOCK == 0
            and physical + size <= (last - first + 1) * BLOCK
            and len(table) == EXTENT.size and EXTENT.unpack(table) == (
                b"XTBL", 1, size, 0, physical, size, zlib.crc32(payload[:BLOCK]), 0),
            "Invalid iOS 16 extent table.")
    require(kernel[56:60] == b"ARMd" and struct.unpack_from("<Q", kernel, 8)[0] == 0
            and struct.unpack_from("<Q", kernel, 32)[0] == 0,
            "Expected an unwrapped AArch64 Android kernel.")
    image_size, flags = struct.unpack_from("<QQ", kernel, 16)
    required = max(offset + len(kernel), image_size)
    reserved = (required + offset - 1) & ~(offset - 1)
    require(flags == 0x0a and image_size >= len(kernel) and not len(kernel) % 8
            and reserved <= PARTITION_BYTES, "Unsupported Android kernel layout.")
    prefix = bytearray(template)
    struct.pack_into("<QQIIQQ", prefix, 16, reserved, flags, offset, len(kernel), 0, 0)
    CONFIG.pack_into(prefix, CONFIG_OFFSET, MAGIC, first, last, size, crc)
    prefix[TABLE_OFFSET:TABLE_OFFSET + len(table)] = table
    return bytes(prefix) + kernel


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("template", type=Path)
    parser.add_argument("stock", type=Path)
    parser.add_argument("stage", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--stock-sha256", required=True)
    parser.add_argument("--template-sha256", required=True)
    parser.add_argument("--lz4", default=os.environ.get("LZ4") or shutil.which("lz4") or "/usr/local/bin/lz4")
    args = parser.parse_args()
    try:
        template = args.template.read_bytes()
        require(sha(template) == args.template_sha256, "Selector template SHA-256 mismatch.")
        stock, kernel = unpack(args.stock, args.lz4)
        require(sha(stock) == args.stock_sha256, "Stock Android boot SHA-256 mismatch.")
        stage = json.loads((args.stage / "ios16-selector-stage.json").read_text())
        table = (args.stage / "ios16-selector-extents.bin").read_bytes()
        payload = (args.stage / "ios16-protected.bin").read_bytes()
        result = wrap(stock, bind(template, kernel, stage, table, payload), args.lz4)
        with args.out.open("xb") as file:
            file.write(result)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")
    print(json.dumps({"image_sha256": sha(result), "stock_sha256": sha(stock),
                      "android_kernel_sha256": sha(kernel), "target": "duchamp boot_b"}, indent=2))


if __name__ == "__main__":
    main()
