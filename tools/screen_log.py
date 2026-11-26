#!/usr/bin/env python3
"""Pictures of a night's run (boot-arg nite): screen.bin, which tools/duchamp_save_logs.sh pulls from var.hfs, to PNGs.

usage: screen_log.py SCREEN.BIN OUT_DIR [--sheet N]

screen.bin (userland/src/screen_log.c): a 4096-byte header "HAKIOS-SCREEN-1\\n<records>\\n<width>\\n<height>\\n<record bytes>\\n...",
then records: u64 frames shown so far, u64 ns since the recording began, u64 when it began (kernel ns), u64 the uptime of
the copy (ns), and width x height RGB pixels. Every record becomes OUT_DIR/shot-NNNN-<seconds>s.png, and every N of them
(default 12) a contact sheet OUT_DIR/sheet-NN.png at half size, 6 across, for a quick look at a whole run. No third-party
modules: the PNGs are written by hand (zlib).
"""
import os
import struct
import sys
import zlib


def png(path, width, height, rgb):
    raw = b''.join(b'\0' + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def half(width, height, rgb):
    w, h = width // 2, height // 2
    out = bytearray(w * h * 3)
    for y in range(h):
        row = (2 * y) * width * 3
        for x in range(w):
            i = row + 2 * x * 3
            out[(y * w + x) * 3:(y * w + x) * 3 + 3] = rgb[i:i + 3]
    return w, h, bytes(out)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    per_sheet = int(sys.argv[sys.argv.index('--sheet') + 1]) if '--sheet' in sys.argv else 12
    data = open(sys.argv[1], 'rb').read()
    head = data[:4096].split(b'\0', 1)[0].decode('latin1').split('\n')
    if head[0] != 'HAKIOS-SCREEN-1':
        sys.exit('screen_log.py: not a screen log')
    records, width, height, record = int(head[1]), int(head[2]), int(head[3]), int(head[4])
    records = min(records, (len(data) - 4096) // record)
    os.makedirs(sys.argv[2], exist_ok=True)
    pixels = width * height * 3
    thumbs = []
    first_uptime = None
    for i in range(records):
        at = 4096 + i * record
        frames, since, began, uptime = struct.unpack_from('<QQQQ', data, at)
        rgb = data[at + 32:at + 32 + pixels]
        if first_uptime is None:
            first_uptime = uptime
        seconds = uptime / 1e9
        png(os.path.join(sys.argv[2], f'shot-{i:04d}-{seconds:07.1f}s.png'), width, height, rgb)
        thumbs.append(half(width, height, rgb))
        if len(thumbs) == per_sheet or i == records - 1:
            tw, th = thumbs[0][0], thumbs[0][1]
            across = 6
            rows = (len(thumbs) + across - 1) // across
            sheet = bytearray(b'\x20' * (across * tw * rows * th * 3))
            for k, (w, h, t) in enumerate(thumbs):
                ox, oy = (k % across) * tw, (k // across) * th
                for y in range(h):
                    start = ((oy + y) * across * tw + ox) * 3
                    sheet[start:start + w * 3] = t[y * w * 3:(y + 1) * w * 3]
            png(os.path.join(sys.argv[2], f'sheet-{(i // per_sheet):02d}.png'), across * tw, rows * th, bytes(sheet))
            thumbs = []
    print(f'screen_log.py: {records} pictures of {width}x{height} into {sys.argv[2]} '
          f'(uptime {first_uptime / 1e9 if first_uptime else 0:.1f} s on)')


if __name__ == '__main__':
    main()
