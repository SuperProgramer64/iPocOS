#!/usr/bin/env python3
"""
The data volume for /private/var: /data/xnu/var.hfs on the phone, and its table in the image. Only from OrangeFox.

  tools/duchamp_var_volume.py SERIAL OUT_TABLE --create GIB    make it: pin, allocate, write in full, HFS Plus, marker. ERASES an old one
  tools/duchamp_var_volume.py SERIAL OUT_TABLE                 only make the table again, from the file on the phone

The volume is formatted here on a sparse file, and only what newfs_hfs wrote goes to the phone: the rest of it is zeros written there.
The last block is the marker that ties the volume to its table: the kernel's hakios.mtkufs.c checks it before anything else.
"""
import os
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from duchamp_extents import parse_rows  # noqa: E402

REMOTE = '/data/xnu/var.hfs'
BLOCK = 4096
MARKER = b'HAKIOS-VAR-0001\0'
MIB = 1 << 20


def table_bytes(rows):
    """crc 0: this file changes, so its extents are told by the marker, not by their contents"""
    out = struct.pack('<4sIQ', b'XTBL', len(rows), sum(r[2] for r in rows))
    at = 0
    for logical, physical, length in rows:
        assert logical == at, f'a hole at {at:#x}: the volume must be written in full'
        assert physical % BLOCK == 0 and length % BLOCK == 0
        at += length
        out += struct.pack('<QQQQ', logical, physical, length, 0)
    return out


def marker_block(table):
    return MARKER + struct.pack('<I', zlib.crc32(table)) + bytes(BLOCK - 20)


def format_volume(path, bytes_):
    """An HFS Plus volume of that size in a sparse file; what it wrote, as (offset, length)"""
    with open(path, 'wb') as f:
        f.truncate(bytes_)
    out = subprocess.run(['hdiutil', 'attach', '-imagekey', 'diskimage-class=CRawDiskImage', '-nomount', path], check=True, capture_output=True, text=True).stdout
    device = out.split()[0]
    try:
        subprocess.run(['newfs_hfs', '-J', '-s', '-b', str(BLOCK), '-v', 'Data', device.replace('disk', 'rdisk')], check=True, capture_output=True)
    finally:
        subprocess.run(['hdiutil', 'detach', device], check=True, capture_output=True)
    regions = []
    with open(path, 'rb') as f:
        fd = f.fileno()
        at = 0
        while at < bytes_:
            try:
                start = os.lseek(fd, at, os.SEEK_DATA)
            except OSError:
                break
            end = os.lseek(fd, start, os.SEEK_HOLE)
            regions.append((start & ~(BLOCK - 1), ((end + BLOCK - 1) & ~(BLOCK - 1))))
            at = end
    # only what is not zero: the file system's own holes are not always holes of the file
    result = []
    with open(path, 'rb') as f:
        for start, end in regions:
            f.seek(start)
            at = start
            while at < end:
                piece = f.read(min(MIB, end - at))
                if any(piece):
                    if result and result[-1][1] == at:
                        result[-1][1] = at + len(piece)
                    else:
                        result.append([at, at + len(piece)])
                at += len(piece)
    return result


def main():
    serial, out = sys.argv[1], Path(sys.argv[2])
    def shell(command):
        return subprocess.run(['adb', '-s', serial, 'shell', command], check=True, capture_output=True, text=True).stdout

    subprocess.run(['adb', '-s', serial, 'push', str(ROOT / 'private/tools/fiemap'), '/tmp/fiemap'], check=True, capture_output=True)
    shell('chmod 755 /tmp/fiemap; mkdir -p /data/xnu')
    if '--create' in sys.argv:
        total = int(sys.argv[sys.argv.index('--create') + 1]) << 30
        print(shell('df -h /data | tail -1').strip())
        with tempfile.TemporaryDirectory(dir=ROOT / 'private/var-volume') as tmp:
            raw = str(Path(tmp) / 'var.raw')
            regions = format_volume(raw, total - BLOCK)
            print(f'{len(regions)} regions, {sum(e - s for s, e in regions) >> 20} MiB of file system to send')
            print(shell(f'rm -f {REMOTE}; touch {REMOTE}; /tmp/fiemap -p {REMOTE} 2>&1 | head -1; fallocate -l {total} {REMOTE} 2>&1; ls -l {REMOTE}').strip())
            print(shell(f'dd if=/dev/zero of={REMOTE} bs=1048576 count={total // MIB} conv=notrunc,fsync 2>&1 | tail -1; sync').strip())
            with open(raw, 'rb') as f:
                for start, end in regions:
                    f.seek(start)
                    piece = Path(tmp) / 'piece'
                    piece.write_bytes(f.read(end - start))
                    subprocess.run(['adb', '-s', serial, 'push', str(piece), '/tmp/piece'], check=True, capture_output=True)
                    shell(f'dd if=/tmp/piece of={REMOTE} bs={BLOCK} seek={start // BLOCK} conv=notrunc 2>/dev/null; rm -f /tmp/piece')
            shell('sync')
    rows = parse_rows(shell(f'/tmp/fiemap -a {REMOTE} 2>&1'))
    table = table_bytes(rows)
    out.write_bytes(table)
    with tempfile.NamedTemporaryFile() as tmp:
        tmp.write(marker_block(table))
        tmp.flush()
        subprocess.run(['adb', '-s', serial, 'push', tmp.name, '/tmp/marker'], check=True, capture_output=True)
    last = sum(r[2] for r in rows) // BLOCK - 1
    print(shell(f'dd if=/tmp/marker of={REMOTE} bs={BLOCK} seek={last} conv=notrunc,fsync 2>&1 | tail -1; rm -f /tmp/marker; sync').strip())
    assert parse_rows(shell(f'/tmp/fiemap -a {REMOTE} 2>&1')) == rows, 'the file moved while the marker was written: run again'
    print(f'{len(rows)} extents, {sum(r[2] for r in rows) >> 20} MiB: {out}')


if __name__ == '__main__':
    main()
