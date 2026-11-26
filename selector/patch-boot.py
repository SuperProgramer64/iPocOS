#!/usr/bin/env python3
"""Wrap a verified Duchamp boot v4 kernel with a selector that boots Android directly."""
import argparse
import json
from pathlib import Path
import shutil
import struct
from portable_boot import KERNEL_LOAD_ALIGNMENT, PARTITION_BYTES, sha, unpack, wrap

STOCK_SHA = "8a7f406b56e6db22a910eef5370e9f2cbcf08a3e7e5be8fff6fbbe19a42058b8"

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
    result = wrap(stock, bytes(prefix) + kernel, args.lz4)
    with args.out.open("xb") as file:
        file.write(result)
    print(json.dumps({"image_sha256": sha(result), "stock_sha256": sha(stock),
                      "android_kernel_sha256": sha(kernel),
                      "target": f"duchamp boot_{args.target_slot}"}, indent=2))

if __name__ == "__main__":
    main()
