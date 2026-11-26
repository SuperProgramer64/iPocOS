#!/usr/bin/env python3
"""Extract transparent sleeping Slowpoke sprite and pack palette + PackBits RLE C header."""
import argparse
from collections import deque
from pathlib import Path
import sys

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
ASSETS = HERE / "assets"
RAW_PATH = ASSETS / "slowpoke-raw.png"
CLEAN_PATH = ASSETS / "slowpoke-sleeping.png"

# Sprite geometry in clean PNG pixel coordinates (tuned from /tmp/slowpoke-grid.png).
NOSE_X = 397
NOSE_Y = 165
BUBBLE_DX = 76   # * 1/100 unit vector outward from nostril
BUBBLE_DY = 26
ZZZ_X = 338
ZZZ_Y = 38


def get_rgba_tuples(img: Image.Image) -> list[tuple[int, int, int, int]]:
    raw = img.tobytes()
    return [(raw[i], raw[i + 1], raw[i + 2], raw[i + 3]) for i in range(0, len(raw), 4)]


def unpremultiply_rgba(rgba_img: Image.Image) -> Image.Image:
    w, h = rgba_img.size
    px = get_rgba_tuples(rgba_img)
    out = []
    for r, g, b, a in px:
        if a == 0:
            out.append((0, 0, 0, 0))
        elif a == 255:
            out.append((r, g, b, 255))
        else:
            out.append((
                min(255, (r * 255 + a // 2) // a),
                min(255, (g * 255 + a // 2) // a),
                min(255, (b * 255 + a // 2) // a),
                a,
            ))
    res = Image.new("RGBA", (w, h))
    res.putdata(out)
    return res


def premultiply_rgba(rgba_img: Image.Image) -> Image.Image:
    w, h = rgba_img.size
    px = get_rgba_tuples(rgba_img)
    out = [
        ((r * a + 127) // 255, (g * a + 127) // 255, (b * a + 127) // 255, a)
        if a < 255 else (r, g, b, 255)
        for r, g, b, a in px
    ]
    res = Image.new("RGBA", (w, h))
    res.putdata(out)
    return res


def extract_clean_sprite(raw_path: Path, clean_path: Path, max_w: int = 440, max_h: int = 340) -> Image.Image:
    img = Image.open(raw_path).convert("RGBA")
    w, h = img.size
    src = get_rgba_tuples(img)

    def is_bg_seed(r: int, g: int, b: int) -> bool:
        return min(r, g, b) >= 230 and (max(r, g, b) - min(r, g, b)) <= 24

    bg = bytearray(w * h)
    q = deque()
    for x in range(w):
        for y in (0, h - 1):
            idx = y * w + x
            r, g, b, _ = src[idx]
            if not bg[idx] and is_bg_seed(r, g, b):
                bg[idx] = 1
                q.append((x, y))
    for y in range(h):
        for x in (0, w - 1):
            idx = y * w + x
            r, g, b, _ = src[idx]
            if not bg[idx] and is_bg_seed(r, g, b):
                bg[idx] = 1
                q.append((x, y))

    # Also seed enclosed pure-white gap inside the curved tail loop (around x=17%..21%, y=52%..64%).
    for fx, fy in ((0.18, 0.56), (0.19, 0.60), (0.17, 0.52)):
        sx, sy = round(w * fx), round(h * fy)
        idx = sy * w + sx
        r, g, b, _ = src[idx]
        if not bg[idx] and min(r, g, b) >= 245 and (max(r, g, b) - min(r, g, b)) <= 10:
            bg[idx] = 1
            q.append((sx, sy))

    while q:
        x, y = q.popleft()
        for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            if 0 <= nx < w and 0 <= ny < h:
                nidx = ny * w + nx
                if not bg[nidx]:
                    r, g, b, _ = src[nidx]
                    if is_bg_seed(r, g, b):
                        bg[nidx] = 1
                        q.append((nx, ny))

    # Distance 1..2 pixels from exterior background -> decontaminate white matte & compute smooth alpha
    near_bg = bytearray(w * h)
    for y in range(h):
        row = y * w
        for x in range(w):
            if bg[row + x]:
                continue
            found = False
            for dy in range(-2, 3):
                yy = y + dy
                if 0 <= yy < h:
                    r2 = yy * w
                    for dx in range(-2, 3):
                        xx = x + dx
                        if 0 <= xx < w and bg[r2 + xx]:
                            found = True
                            break
                if found:
                    break
            if found:
                near_bg[row + x] = 1

    out = [(0, 0, 0, 0)] * (w * h)
    for idx, (r, g, b, _) in enumerate(src):
        if bg[idx]:
            out[idx] = (0, 0, 0, 0)
        elif near_bg[idx]:
            sat = max(r, g, b) - min(r, g, b)
            luma = (r * 3 + g * 6 + b) // 10
            if sat <= 40 and luma >= 96:
                a = max(0, min(255, round(255 * (242 - luma) / (242 - 74))))
                if a <= 10:
                    out[idx] = (0, 0, 0, 0)
                else:
                    dr = max(0, min(255, round((r - (255 - a)) * 255 / a)))
                    dg = max(0, min(255, round((g - (255 - a)) * 255 / a)))
                    db = max(0, min(255, round((b - (255 - a)) * 255 / a)))
                    out[idx] = (dr, dg, db, a)
            else:
                out[idx] = (r, g, b, 255)
        else:
            out[idx] = (r, g, b, 255)

    clean = Image.new("RGBA", (w, h))
    clean.putdata(out)

    # Crop tightly around opaque/semi-opaque artwork
    bbox = clean.getbbox()
    assert bbox is not None, "Extracted sprite is completely empty!"
    clean = clean.crop(bbox)

    # Resize cleanly via premultiplied alpha to target display dimensions
    scale = min(max_w / clean.width, max_h / clean.height)
    nw = max(1, round(clean.width * scale))
    nh = max(1, round(clean.height * scale))
    premul = premultiply_rgba(clean).resize((nw, nh), Image.Resampling.LANCZOS)
    final = unpremultiply_rgba(premul)

    # Add 4px transparent safety padding so outline/bubble edge stays clean
    padded = Image.new("RGBA", (final.width + 8, final.height + 8), (0, 0, 0, 0))
    padded.paste(final, (4, 4))
    clean_path.parent.mkdir(parents=True, exist_ok=True)
    padded.save(clean_path)
    return padded


def save_grid_preview(sprite: Image.Image, out_path: Path) -> None:
    w, h = sprite.size
    canvas = Image.new("RGBA", (w * 2 + 120, h + 120), (32, 32, 32, 255))
    # Dark panel left, Light panel right
    draw = ImageDraw.Draw(canvas)
    draw.rectangle((20, 40, 20 + w, 40 + h), fill=(0, 0, 0, 255))
    draw.rectangle((60 + w, 40, 60 + w * 2, 40 + h), fill=(246, 247, 249, 255))
    canvas.alpha_composite(sprite, (20, 40))
    canvas.alpha_composite(sprite, (60 + w, 40))
    for ox in (20, 60 + w):
        for gx in range(0, w, 40):
            draw.line((ox + gx, 40, ox + gx, 40 + h), fill=(80, 180, 255, 110), width=1)
            draw.text((ox + gx + 2, 24), str(gx), fill=(180, 220, 255, 255))
        for gy in range(0, h, 40):
            draw.line((ox, 40 + gy, ox + w, 40 + gy), fill=(80, 180, 255, 110), width=1)
            if ox == 20:
                draw.text((2, 40 + gy - 6), str(gy), fill=(180, 220, 255, 255))
    canvas.save(out_path)


def packbits_encode(indices: list[int]) -> list[int]:
    out: list[int] = []
    i = 0
    n = len(indices)
    while i < n:
        run_val = indices[i]
        run_len = 1
        while i + run_len < n and run_len < 130 and indices[i + run_len] == run_val:
            run_len += 1
        if run_len >= 3:
            out.append(128 + (run_len - 3))
            out.append(run_val)
            i += run_len
            continue
        lit_start = i
        lit_len = 0
        while i < n and lit_len < 128:
            val = indices[i]
            same = 1
            while i + same < n and same < 3 and indices[i + same] == val:
                same += 1
            if same >= 3 and lit_len > 0:
                break
            if same >= 3 and lit_len == 0:
                break
            lit_len += 1
            i += 1
        if lit_len > 0:
            out.append(lit_len - 1)
            out.extend(indices[lit_start:lit_start + lit_len])
    return out


def packbits_decode(rle: list[int], expected: int) -> list[int]:
    dec: list[int] = []
    i = 0
    while i < len(rle):
        b = rle[i]
        i += 1
        if b < 128:
            count = b + 1
            dec.extend(rle[i:i + count])
            i += count
        else:
            count = (b - 128) + 3
            val = rle[i]
            i += 1
            dec.extend([val] * count)
    assert len(dec) == expected, f"Decoded {len(dec)} != {expected}"
    return dec


def encode_header(clean_path: Path, out_header: Path, opaque_colors: int = 32,
                  rle_bin: Path | None = None) -> None:
    sprite = Image.open(clean_path).convert("RGBA")
    w, h = sprite.size
    rgba = get_rgba_tuples(sprite)

    # Quantize opaque colors separately with no dithering so solid fills stay clean RLE runs
    opaque_pts = [(r, g, b) for r, g, b, a in rgba if a >= 244]
    assert opaque_pts, "No opaque pixels in sprite"
    sample_img = Image.new("RGB", (len(opaque_pts), 1))
    sample_img.putdata(opaque_pts)
    q_img = sample_img.quantize(colors=opaque_colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    raw_pal = q_img.getpalette() or []
    base_pal = []
    for k in range(opaque_colors):
        if k * 3 + 2 < len(raw_pal):
            c = (raw_pal[k * 3], raw_pal[k * 3 + 1], raw_pal[k * 3 + 2])
            if c not in base_pal:
                base_pal.append(c)

    # Quantize semi-transparent edge pixels using 12 edge colors * 7 alpha buckets
    edge_pts = [(r, g, b) for r, g, b, a in rgba if 12 <= a < 244]
    edge_pal = []
    if edge_pts:
        e_img = Image.new("RGB", (len(edge_pts), 1))
        e_img.putdata(edge_pts)
        qe = e_img.quantize(colors=12, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
        ep = qe.getpalette() or []
        for k in range(12):
            if k * 3 + 2 < len(ep):
                c = (ep[k * 3], ep[k * 3 + 1], ep[k * 3 + 2])
                if c not in edge_pal:
                    edge_pal.append(c)

    palette: list[int] = [0x00000000]
    pal_map: dict[int, int] = {0x00000000: 0}

    def add_color(argb: int) -> int:
        idx = pal_map.get(argb)
        if idx is None:
            idx = len(palette)
            assert idx < 256, "Sprite palette exceeded 256 entries"
            palette.append(argb)
            pal_map[argb] = idx
        return idx

    def nearest(rgb: tuple[int, int, int], pal: list[tuple[int, int, int]]) -> tuple[int, int, int]:
        r0, g0, b0 = rgb
        return min(pal, key=lambda c: (c[0] - r0) ** 2 + (c[1] - g0) ** 2 + (c[2] - b0) ** 2)

    alpha_levels = (32, 64, 96, 128, 160, 192, 224)
    indices: list[int] = []
    for r, g, b, a in rgba:
        if a < 16:
            indices.append(0)
        elif a >= 244:
            nr, ng, nb = nearest((r, g, b), base_pal)
            argb = (0xff << 24) | (nr << 16) | (ng << 8) | nb
            indices.append(add_color(argb))
        else:
            nr, ng, nb = nearest((r, g, b), edge_pal or base_pal)
            na = min(alpha_levels, key=lambda v: abs(v - a))
            argb = (na << 24) | (nr << 16) | (ng << 8) | nb
            indices.append(add_color(argb))

    rle = packbits_encode(indices)
    assert packbits_decode(rle, w * h) == indices
    assert len(rle) <= 65536, f"Slowpoke RLE too large ({len(rle)} B > 65536 B)"
    if rle_bin is not None:
        rle_bin.write_bytes(bytes(rle))

    with out_header.open("w") as out:
        out.write("/* Generated by make-slowpoke-sprite.py from assets/slowpoke-sleeping.png. */\n")
        out.write("#ifndef HAKIOS_SLOWPOKE_SPRITE_H\n#define HAKIOS_SLOWPOKE_SPRITE_H\n\n")
        out.write("#define SLOWPOKE_RLE_OFFSET 0x78000u\n")
        out.write(f"#define SLOWPOKE_W {w}u\n")
        out.write(f"#define SLOWPOKE_H {h}u\n")
        out.write(f"#define SLOWPOKE_NOSE_X {NOSE_X}u\n")
        out.write(f"#define SLOWPOKE_NOSE_Y {NOSE_Y}u\n")
        out.write(f"#define SLOWPOKE_BUBBLE_DX ({BUBBLE_DX})\n")
        out.write(f"#define SLOWPOKE_BUBBLE_DY ({BUBBLE_DY})\n")
        out.write(f"#define SLOWPOKE_ZZZ_X {ZZZ_X}u\n")
        out.write(f"#define SLOWPOKE_ZZZ_Y {ZZZ_Y}u\n")
        out.write(f"#define SLOWPOKE_PAL_LEN {len(palette)}u\n")
        out.write(f"#define SLOWPOKE_RLE_LEN {len(rle)}u\n\n")
        out.write(f"static const uint32_t slowpoke_palette[{len(palette)}] = {{\n")
        for off in range(0, len(palette), 8):
            out.write("    " + ", ".join(f"0x{c:08x}u" for c in palette[off:off + 8]) + ",\n")
        out.write("};\n\n")
        out.write("#ifdef BOOT_PICKER_PREVIEW\n")
        out.write(f"static const uint8_t slowpoke_rle_data[{len(rle)}] = {{\n")
        for off in range(0, len(rle), 16):
            out.write("    " + ", ".join(f"0x{b:02x}" for b in rle[off:off + 16]) + ",\n")
        out.write("};\n#define slowpoke_rle slowpoke_rle_data\n#else\n")
        out.write("#define slowpoke_rle ((const uint8_t *)(0x40000000ULL + SLOWPOKE_RLE_OFFSET))\n")
        out.write("#endif\n\n#endif\n")
    print(f"slowpoke-sprite.h: {w}x{h}, {len(palette)} palette entries, {len(rle)} B RLE")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("out_header", nargs="?", type=Path)
    parser.add_argument("--rle-bin", type=Path, help="Write raw PackBits RLE bytes for boot image header placement")
    parser.add_argument("--sprite", type=Path, help="Use a local cleaned 448x236 RGBA asset")
    parser.add_argument("--extract", action="store_true", help="Extract clean PNG from slowpoke-raw.png")
    parser.add_argument("--preview", type=Path, help="Save coordinate grid preview PNG")
    parser.add_argument("--max-w", type=int, default=440)
    parser.add_argument("--max-h", type=int, default=340)
    args = parser.parse_args()

    if args.sprite:
        source = args.sprite
        with Image.open(source) as image:
            if image.size != (448, 236):
                parser.error("--sprite must be 448x236 so the animation anchors fit")
    elif args.extract or not CLEAN_PATH.exists():
        source = CLEAN_PATH
        sprite = extract_clean_sprite(RAW_PATH, CLEAN_PATH, args.max_w, args.max_h)
        if args.preview:
            save_grid_preview(sprite, args.preview)
    else:
        source = CLEAN_PATH
        if args.preview:
            save_grid_preview(Image.open(source).convert("RGBA"), args.preview)

    if args.out_header:
        encode_header(source, args.out_header, rle_bin=args.rle_bin)


if __name__ == "__main__":
    main()
