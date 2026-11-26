#!/usr/bin/env python3
"""Prepare iOS 16's relative extent maps for the dedicated hakios16 partition."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

BLOCK = 4096
ALIGN = 1 << 20
LEGACY_SHA = "d8884a5146464ca573ae1ca651ff73a51fb4b34def0934ebfaf6d13d4683101d"

def extent(offset, length, block_crc=0):
    assert offset % BLOCK == length % BLOCK == 0 and length > 0
    return struct.pack("<4sIQQQQII", b"XTBL", 1, length, 0, offset, length, block_crc, 0)

def aligned(value):
    return (value + ALIGN - 1) & ~(ALIGN - 1)

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("layout", type=Path)
parser.add_argument("legacy_payload", type=Path)
parser.add_argument("system_apfs", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--payload-sha256", default=LEGACY_SHA,
                    help="Expected SHA-256 of your compatible, locally built iOS 16 boot payload.")
parser.add_argument("--grow-data", action="store_true",
                    help="Stage an extent map using the rest of hakios16. Does not resize HFS+.")
args = parser.parse_args()
for file in (args.layout, args.legacy_payload, args.system_apfs):
    assert file.is_file(), f"Expected a local regular file: {file}"
plan = json.loads(args.layout.read_text())
part = plan["ios"]
assert part["name"] == "hakios16" and plan["logical_sector_bytes"] == BLOCK
assert part["bytes"] == (part["last_lba"] - part["first_lba"] + 1) * BLOCK
assert plan["android"]["bytes"] == part["bytes"]
assert plan["android"]["last_lba"] + 1 == part["first_lba"]
raw = args.legacy_payload.read_bytes()
if hashlib.sha256(raw).hexdigest() != args.payload_sha256:
    parser.error("Boot payload SHA-256 mismatch.")
assert (0x100000 <= len(raw) <= 0x7000000
        and raw[0x38:0x3c] == b"ARMd" and len(raw) % BLOCK == 0)
system_size = args.system_apfs.stat().st_size
sys_magic, _, expected_size = struct.unpack_from("<4sIQ", raw, 0xe0000)
assert sys_magic == b"XTBL" and expected_size == system_size
with args.system_apfs.open("rb") as f:
    block = f.read(BLOCK)
assert block[32:36] == b"NXSB" and len(block) == BLOCK
expected_crc, = struct.unpack_from("<I", raw, 0xe0000 + 16 + 24)
assert zlib.crc32(block) == expected_crc, "APFS header differs from the boot payload's table"
magic, old_var_table_size, var_at = struct.unpack_from("<4sIQ", raw, 0xffff0)
assert (magic == b"VTBL" and old_var_table_size >= 48
        and 0x100000 <= var_at <= len(raw) - old_var_table_size)
vmagic, _, data_size = struct.unpack_from("<4sIQ", raw, var_at)
assert vmagic == b"XTBL"
boot_offset = ALIGN
system_offset = aligned(boot_offset + len(raw))
data_offset = aligned(system_offset + system_size)
assert data_size % BLOCK == 0 and data_offset + data_size <= part["bytes"]
original_data_size = data_size
if args.grow_data:
    data_size = part["bytes"] - data_offset
    if data_size <= original_data_size:
        parser.error("No space to grow the HFS+ Data volume in hakios16")
system_table = extent(system_offset, system_size, zlib.crc32(block))
data_table = extent(data_offset, data_size)
marker = b"HAKIOS-VAR-0001\0" + struct.pack("<I", zlib.crc32(data_table)) + bytes(BLOCK - 20)
assert len(marker) == BLOCK
payload = bytearray(raw)
assert payload[:0x60000].count(b"userdata\0") == 1
at = payload.index(b"userdata\0", 0, 0x60000)
payload[at:at + 8] = b"hakios16"
payload[0xe0000:0xe0000 + len(system_table)] = system_table
payload[var_at:var_at + len(data_table)] = data_table
struct.pack_into("<I", payload, 0xffff4, len(data_table))
assert len(payload) == len(raw)
boot_table = extent(boot_offset, len(payload), zlib.crc32(payload[:BLOCK]))

args.output.mkdir(parents=True, exist_ok=False)
(args.output / "ios16-selector-extents.bin").write_bytes(boot_table)
(args.output / "ios16-protected.bin").write_bytes(payload)
(args.output / "ios16-data-marker.bin").write_bytes(marker)
stage = {
    "partition": "hakios16", "partition_first_lba": part["first_lba"],
    "partition_last_lba": part["last_lba"],
    "sha256": hashlib.sha256(payload).hexdigest(),
    "crc32": zlib.crc32(payload), "extents": 1, "size": len(payload),
    "boot_offset_bytes": boot_offset, "system_offset_bytes": system_offset,
    "system_size_bytes": system_size, "data_offset_bytes": data_offset,
    "data_size_bytes": data_size, "data_marker_offset_bytes": data_offset + data_size - BLOCK,
}
if args.grow_data:
    stage["original_data_size_bytes"] = original_data_size
    stage["data_filesystem_target_bytes"] = data_size - BLOCK
(args.output / "ios16-selector-stage.json").write_text(json.dumps(stage, indent=2) + "\n")
print(json.dumps(stage, indent=2))
