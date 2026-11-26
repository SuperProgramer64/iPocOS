#!/usr/bin/env python3
"""Prepare a 50/50 GPT proposal from saved disk sectors. This tool works on files only."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import uuid
import zlib

BLOCK = 4096
NAME = "hakios16"
GUID = uuid.UUID("0fc63daf-8483-4772-8e79-3d69d8477de4")

def crc(blob):
    return zlib.crc32(blob)

def hsha(blob):
    return hashlib.sha256(blob).hexdigest()

def parse_header(raw):
    if len(raw) != BLOCK or raw[:8] != b"EFI PART":
        raise ValueError("Invalid GPT header")
    size, checksum = struct.unpack_from("<II", raw, 12)
    if not 92 <= size <= BLOCK:
        raise ValueError("Invalid GPT header size")
    copied = bytearray(raw[:size])
    copied[16:20] = bytes(4)
    if crc(copied) != checksum:
        raise ValueError("GPT header CRC does not match")
    return struct.unpack_from("<QQQQ16sQIII", raw, 24)

def updated_header(raw, table_crc, count):
    out = bytearray(raw)
    size, = struct.unpack_from("<I", out, 12)
    struct.pack_into("<I", out, 80, count)
    struct.pack_into("<I", out, 88, table_crc)
    struct.pack_into("<I", out, 16, 0)
    struct.pack_into("<I", out, 16, crc(out[:size]))
    return bytes(out)

def prepare(snapshot):
    primary = (snapshot / "primary-header.bin").read_bytes()
    backup = (snapshot / "backup-header.bin").read_bytes()
    original = (snapshot / "primary-table.bin").read_bytes()
    other = (snapshot / "backup-table.bin").read_bytes()
    p, b = parse_header(primary), parse_header(backup)
    if not (p[0] == b[1] == 1 and p[1] == b[0] and p[2:5] == b[2:5] and p[6:] == b[6:]):
        raise ValueError("GPT copies disagree")
    count, size, checksum = p[6:]
    table_bytes = count * size
    if (original != other or not 128 <= size <= BLOCK
            or not 0 < table_bytes <= len(original)
            or len(original) % BLOCK or crc(original[:table_bytes]) != checksum):
        raise ValueError("GPT entry table CRC or layout mismatch")
    used, used_names, unused = [], set(), []
    for index in range(count):
        at = index * size
        entry = original[at:at + size]
        if entry[:16] == bytes(16):
            unused.append(at)
            continue
        name = entry[56:128].decode("utf-16le").rstrip("\0")
        first, last = struct.unpack_from("<QQ", entry, 32)
        if not p[2] <= first <= last <= p[3] or name in used_names:
            raise ValueError("Invalid GPT ranges or duplicate partition name")
        used.append((first, last, name, at))
        used_names.add(name)
    ordered = sorted(used)
    if any(a[1] >= b[0] for a, b in zip(ordered, ordered[1:])):
        raise ValueError("Existing partitions overlap")
    if NAME in used_names:
        raise ValueError("The hakios16 partition already exists")
    original_count = count
    if not unused:
        # Duchamp declares 90 entries. The final GPT sector has six unused
        # entry-sized positions that can be brought into the CRC without moving either table.
        if table_bytes + size > len(original) or any(original[table_bytes:table_bytes + size]):
            raise ValueError("No room to add an entry without moving GPT sectors")
        count += 1
        unused.append(table_bytes)
        table_bytes += size
    sectors = len(original) // BLOCK
    if p[5] < 2 or p[5] + sectors > p[2] or b[5] <= b[3] or b[5] + sectors > b[0]:
        raise ValueError("GPT table placement overlaps usable space")
    first, last, _, data_at = next(row for row in used if row[2] == "userdata")
    blocks = last - first + 1
    if blocks % 2 or blocks * BLOCK < 2 * (144 << 30):
        raise ValueError("Exact half split does not fit the current iOS data volume and system")
    half = blocks // 2
    middle = first + half
    table = bytearray(original)
    struct.pack_into("<Q", table, data_at + 40, middle - 1)
    # Keep existing IDs and all other entries. Derive a stable new UUID for this disk.
    new_id = uuid.uuid5(uuid.UUID(bytes_le=p[4]), NAME).bytes_le
    new = struct.pack("<16s16sQQQ", GUID.bytes_le, new_id, middle, last, 0)
    new += NAME.encode("utf-16le").ljust(72, b"\0")
    slot = unused[0]
    table[slot:slot + size] = new.ljust(size, b"\0")
    crc_after = crc(table[:table_bytes])
    new_p, new_b = updated_header(primary, crc_after, count), updated_header(backup, crc_after, count)
    assert parse_header(new_p)[-1] == parse_header(new_b)[-1] == crc_after
    plan = {
        "status": "offline-proposal; existing Android F2FS must be backed up and shrunk first",
        "logical_sector_bytes": BLOCK,
        "android": {"name": "userdata", "first_lba": first, "last_lba": middle - 1, "bytes": half * BLOCK},
        "ios": {"name": NAME, "first_lba": middle, "last_lba": last, "bytes": half * BLOCK},
        "original_table_sha256": hsha(original),
        "original_entry_count": original_count, "proposed_entry_count": count,
        "primary_header_lba": p[0], "backup_header_lba": b[0],
        "primary_table_lba": p[5], "backup_table_lba": b[5],
    }
    return plan, bytes(table), new_p, new_b

def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("snapshot", type=Path)
    cli.add_argument("output", type=Path)
    args = cli.parse_args()
    plan, table, primary, backup = prepare(args.snapshot)
    args.output.mkdir(parents=True, exist_ok=False)
    for name, data in {"primary-table.bin": table, "backup-table.bin": table,
                       "primary-header.bin": primary, "backup-header.bin": backup}.items():
        (args.output / name).write_bytes(data)
    (args.output / "layout.json").write_text(json.dumps(plan, indent=2) + "\n")
    print(json.dumps(plan, indent=2))

if __name__ == "__main__":
    main()
