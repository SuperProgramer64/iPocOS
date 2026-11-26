#!/usr/bin/env python3
"""Read and save both copies of the Poco GPT and report its 50/50 layout."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import zlib

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("out", type=Path)
parser.add_argument("--serial", default="YOUR_ADB_SERIAL")
args = parser.parse_args()
adb = ["adb", "-P", "5038", "-s", args.serial]

def run(*command):
    return subprocess.check_output([*adb, *command], timeout=30)

def read(lba, count):
    return run("exec-out", f"dd if=/dev/block/sdc bs=4096 skip={lba} count={count} 2>/dev/null")

def parse_header(block):
    assert len(block) == 4096 and block[:8] == b"EFI PART"
    size, crc = struct.unpack_from("<II", block, 12)
    assert 92 <= size <= 4096
    check = bytearray(block[:size])
    struct.pack_into("<I", check, 16, 0)
    assert zlib.crc32(check) == crc
    return struct.unpack_from("<QQQQ16sQIII", block, 24)

def entries(header):
    lba, count, size, crc = header[5:]
    count_bytes = count * size
    assert 128 <= size <= 4096 and 0 < count_bytes <= 1024 * 1024
    blocks = (count_bytes + 4095) // 4096
    raw = read(lba, blocks)
    assert len(raw) == blocks * 4096 and zlib.crc32(raw[:count_bytes]) == crc
    return raw

assert run("get-state").strip() == b"recovery"
sector = int(run("shell", "cat /sys/class/block/sdc/queue/logical_block_size"))
total = int(run("shell", "cat /sys/class/block/sdc/size")) * 512 // sector
assert sector == 4096
mbr = read(0, 1)
primary, backup = read(1, 1), read(total - 1, 1)
p, b = parse_header(primary), parse_header(backup)
assert p[0:2] == b[1::-1] == (1, total - 1)
assert p[2:5] == b[2:5]
table, backup_table = entries(p), entries(b)
assert table == backup_table
parts = {}
for at in range(0, p[6] * p[7], p[7]):
    entry = table[at:at + p[7]]
    if not any(entry[:16]):
        continue
    name = entry[56:128].decode("utf-16le").rstrip("\0")
    assert name not in parts
    parts[name] = struct.unpack_from("<QQ", entry, 32)
start, end = parts["userdata"]
def describe(first, last):
    size = (last - first + 1) * sector
    return {"first_lba": first, "last_lba": last, "bytes": size,
            "GB": size / 1e9, "GiB": size / 2**30}

args.out.mkdir(parents=True, exist_ok=False)
for name, blob in {"mbr.bin": mbr, "primary-header.bin": primary,
                   "backup-header.bin": backup, "primary-table.bin": table,
                   "backup-table.bin": backup_table}.items():
    (args.out / name).write_bytes(blob)
if "hakios16" in parts:
    ios_start, ios_end = parts["hakios16"]
    assert start <= end < ios_start <= ios_end
    assert end + 1 == ios_start and end - start == ios_end - ios_start
    status = "verified existing 50/50 split"
    android = describe(start, end)
    ios = describe(ios_start, ios_end)
else:
    assert (end - start + 1) % 2 == 0
    mid = start + (end - start + 1) // 2
    status = "read-only proposal; F2FS segment alignment and recoverable backup pending"
    android = describe(start, mid - 1)
    ios = describe(mid, end)

plan = {
    "status": status,
    "logical_sector_bytes": sector,
    "userdata": describe(start, end),
    "android_50_percent": android,
    "ios_50_percent": ios,
}
(args.out / "plan.json").write_text(json.dumps(plan, indent=2) + "\n")
print(json.dumps(plan, indent=2))
