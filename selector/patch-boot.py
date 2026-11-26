#!/usr/bin/env python3
"""Wrap a verified Duchamp boot v4 kernel with a selector that boots Android directly."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess

BLOCK = 4096
PARTITION_BYTES = 64 << 20
KERNEL_LOAD_ALIGNMENT = 2 << 20
STOCK_SHA = "8a7f406b56e6db22a910eef5370e9f2cbcf08a3e7e5be8fff6fbbe19a42058b8"

def sha(data):
    return hashlib.sha256(data).hexdigest()

def unpack(path, lz4):
    if not path.is_file():
        raise ValueError("Expected a regular image file")
    image = path.read_bytes()
    if len(image) != PARTITION_BYTES or image[:8] != b"ANDROID!":
        raise ValueError("Expected a 64 MiB Duchamp boot partition dump")
    kernel_len, ramdisk_len = struct.unpack_from("<II", image, 8)
    version = struct.unpack_from("<I", image, 40)[0]
    signature = struct.unpack_from("<I", image, 1580)[0]
    if version != 4 or ramdisk_len or signature or not 0 < kernel_len <= len(image) - BLOCK:
        raise ValueError("Unsupported boot header or payload layout")
    kernel = subprocess.check_output([lz4, "-dc"], input=image[BLOCK:BLOCK + kernel_len])
    if kernel[56:60] != b"ARMd" or struct.unpack_from("<Q", kernel, 8)[0]:
        raise ValueError("Unsupported AArch64 kernel header")
    return image, kernel

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock", type=Path)
    parser.add_argument("template", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--stock-sha256", default=STOCK_SHA,
                        help="Hash from a verified ROM or a trusted partition backup")
    parser.add_argument("--template-sha256", required=True,
                        help="Hash from the local slot A selector build manifest")
    parser.add_argument("--target-slot", choices=("a", "b"), default="a",
                        help="Intended slot reported in the output manifest")
    parser.add_argument("--lz4", default=shutil.which("lz4") or "/usr/local/bin/lz4")
    args = parser.parse_args()
    stock, kernel = unpack(args.stock, args.lz4)
    template, loader = unpack(args.template, args.lz4)
    if sha(stock) != args.stock_sha256 or sha(template) != args.template_sha256:
        raise ValueError("Input SHA-256 does not match the expected image")
    if struct.unpack_from("<Q", kernel, 32)[0]:
        raise ValueError("Stock boot already contains an unknown wrapper")
    offset, length = struct.unpack_from("<II", loader, 32)
    if (offset != 0x200000 or offset + length != len(loader)
            or b"entering stock Android kernel" not in loader[:0x60000]
            or b"switching via recovery" in loader[:0x60000]
            or loader[0x64000:0x64004] != b"XTBL"):
        raise ValueError("Template is not a compatible slot A selector")
    _, nested_flags = struct.unpack_from("<QQ", loader, offset + 16)
    kernel_image_size, kernel_flags = struct.unpack_from("<QQ", kernel, 16)
    required = max(offset + len(kernel), kernel_image_size)
    reserved = (required + KERNEL_LOAD_ALIGNMENT - 1) & ~(KERNEL_LOAD_ALIGNMENT - 1)
    if (loader[offset + 56:offset + 60] != b"ARMd"
            or kernel_flags != nested_flags
            or kernel_image_size < len(kernel)
            or len(kernel) % 8
            or reserved > PARTITION_BYTES):
        raise ValueError("This ROM layout differs; rebuild and validate the selector before patching")
    prefix = bytearray(loader[:offset])
    struct.pack_into("<Q", prefix, 16, reserved)
    struct.pack_into("<I", prefix, 36, len(kernel))
    blob = bytes(prefix) + kernel
    compressed = subprocess.check_output([args.lz4, "-l", "-12", "-c"], input=blob)
    if len(compressed) > PARTITION_BYTES - BLOCK:
        raise ValueError("Boot image does not fit")
    if subprocess.check_output([args.lz4, "-dc"], input=compressed) != blob:
        raise ValueError("Boot image failed readback")
    header = bytearray(stock[:BLOCK])
    struct.pack_into("<I", header, 8, len(compressed))
    result = (header + compressed).ljust(PARTITION_BYTES, b"\0")
    with args.out.open("xb") as file:
        file.write(result)
    print(json.dumps({"image_sha256": sha(result), "stock_sha256": sha(stock),
                      "android_kernel_sha256": sha(kernel),
                      "target": f"duchamp boot_{args.target_slot}"}, indent=2))

if __name__ == "__main__":
    main()
