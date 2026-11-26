#!/usr/bin/env python3
"""Build a selector's local XTBL and manifest from a verified pinned-file FIEMAP."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import zlib

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("payload", type=Path)
parser.add_argument("fiemap", type=Path, help="Output after pinning and sync; offsets must be relative to userdata")
parser.add_argument("output", type=Path)
parser.add_argument("--phone-sha256", required=True)
args = parser.parse_args()
boot = args.payload.read_bytes()
assert boot[56:60] == b"ARMd" and 0 < len(boot) <= 0x7000000 and len(boot) % 4096 == 0
digest = hashlib.sha256(boot).hexdigest()
assert digest == args.phone_sha256, "Re-read and verify the staged payload on the phone"
pattern = re.compile(r"^\d+ logical (0x[\da-f]+|0) physical (0x[\da-f]+|0) length (0x[\da-f]+) flags (0x[\da-f]+|0)$")
rows = []
covered = 0
for line in args.fiemap.read_text().splitlines():
    match = pattern.fullmatch(line.strip())
    if not match:
        continue
    logical, physical, length, flags = (int(v, 0) for v in match.groups())
    assert logical == covered and length > 0 and logical + length <= len(boot)
    assert physical > 0 and (logical | physical | length) % 4096 == 0
    assert flags & ~1 == 0, "An extent is not fully written, plain and stable"
    rows.append(struct.pack("<QQQII", logical, physical, length,
                            zlib.crc32(boot[logical:logical + 4096]), 0))
    covered += length
assert covered == len(boot) and (len(rows) * 32 + 16) <= 0x10000
table = struct.pack("<4sIQ", b"XTBL", len(rows), len(boot)) + b"".join(rows)
args.output.mkdir(parents=True, exist_ok=False)
(args.output / "ios16-selector-extents.bin").write_bytes(table)
(args.output / "ios16-selector-stage.json").write_text(json.dumps({
    "partition": "userdata", "sha256": digest, "crc32": zlib.crc32(boot),
    "extents": len(rows), "size": len(boot),
}, indent=2) + "\n")
