#!/usr/bin/env python3
"""
Where system.apfs lies on the phone, as the table the loader reads it by (duchamp-kernel/mtkufs_core.h, "XTBL").

  tools/duchamp_extents.py SERIAL OUT.bin [LOCAL_COPY [REMOTE_PATH]]

Runs FIEMAP on the phone (from OrangeFox), pinning the file so that F2FS's cleaner leaves it where it is. The check value
of each extent, a CRC of its first 4 KiB, comes from the local copy, which must be the same file: the phone's SHA-256 is
compared to it. The loader refuses an extent that no longer says the same, so an old table fails instead of booting
something else.
"""
import hashlib
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REMOTE = '/data/xnu/system.apfs'
BLOCK = 4096


FIEMAP_UNKNOWN = 0x2
FIEMAP_DELALLOC = 0x4


def parse_rows(text):
    rows = []
    for line in text.splitlines():
        m = re.match(r'(\d+) logical (0x[0-9a-f]+|0) physical (0x[0-9a-f]+|0) length (0x[0-9a-f]+) flags (0x[0-9a-f]+|0)', line)
        if m:
            physical, flags = int(m[3], 16), int(m[5], 16)
            if physical == 0 or flags & (FIEMAP_UNKNOWN | FIEMAP_DELALLOC):
                sys.exit(f'extent {m[1]} is not on the storage yet (physical {physical:#x}, flags {flags:#x}): sync, and run again')
            rows.append((int(m[2], 16), physical, int(m[4], 16)))
    return rows


def build_table(rows, read_first_block):
    size = sum(r[2] for r in rows)
    out = struct.pack('<4sIQ', b'XTBL', len(rows), size)
    at = 0
    for logical, physical, length in rows:
        assert logical == at, f'a hole at {at:#x}'
        at += length
        crc = zlib.crc32(read_first_block(logical))
        out += struct.pack('<QQQII', logical, physical, length, crc, 0)
    return out


def main():
    serial, out = sys.argv[1], Path(sys.argv[2])
    local = Path(sys.argv[3]) if len(sys.argv) > 3 else Path('/path/to/hakios-build-tools/userland/system.apfs')
    remote = sys.argv[4] if len(sys.argv) > 4 else REMOTE
    fiemap = ROOT / 'private/tools/fiemap'
    shell = lambda c: subprocess.run(['adb', '-s', serial, 'shell', c], check=True, capture_output=True, text=True).stdout
    subprocess.run(['adb', '-s', serial, 'push', str(fiemap), '/tmp/fiemap'], check=True, capture_output=True)
    text = shell(f'chmod 755 /tmp/fiemap; sync; sleep 2; /tmp/fiemap -p {remote} 2>&1')
    print('\n'.join(l for l in text.splitlines() if 'pin' in l))
    rows = parse_rows(text)
    h = hashlib.sha256()
    with local.open('rb') as f:
        while piece := f.read(1 << 24):
            h.update(piece)
    theirs = shell(f'sha256sum {remote}').split()[0]
    assert h.hexdigest() == theirs, f'the local copy is not the phone\'s file: {h.hexdigest()} {theirs}'
    with local.open('rb') as f:
        def first_block(at):
            f.seek(at)
            return f.read(BLOCK)
        table = build_table(rows, first_block)
    out.write_bytes(table)
    print(f'{len(rows)} extents, {sum(r[2] for r in rows)} bytes, sha256 {theirs[:16]}: {out}')


if __name__ == '__main__':
    main()
