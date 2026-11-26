#!/usr/bin/env python3
"""Build iPocOS Slot A and Slot B boot images with touch + sun/moon selector and zero-reboot boot."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import sys
import time

from portable_boot import CONFIG_OFFSET, FONT_OFFSET, SPRITE_OFFSET, TABLE_OFFSET, make_template

options = set(sys.argv[1:])
if not options:
    options = {"--slot-a", "--slot-b"}
assert options <= {"--slot-a", "--slot-b", "--diagnose-android", "--portable-template"}, f"Unsupported flags: {sorted(options)}"
portable = options == {"--portable-template"}
assert portable or "--portable-template" not in options

diagnose = "--diagnose-android" in options
assert not diagnose or options == {"--slot-a", "--diagnose-android"}

HERE = Path(__file__).resolve().parent
PROJECT = Path(os.environ.get("IPOCOS_WORKSPACE", str(HERE.parent)))
SOURCE = PROJECT / "source/loader/duchamp-loader-ios18-profile"
FT_CORE_H = PROJECT / "source/duchamp-xnu-11215/bsd/dev/hakios.ft_core.h"
ARTIFACTS = Path(os.environ.get("IPOCOS_OUTPUT_DIR", str(PROJECT / "artifacts")))
STAGE_DIR = Path(os.environ.get("IPOCOS_STAGE_DIR", str(PROJECT / "artifacts")))
LZ4 = os.environ.get("LZ4", shutil.which("lz4") or "/usr/local/bin/lz4")
ZIG = Path.home() / ".local/zig-x86_64-macos-0.14.1/zig"
linker = [os.environ["LD_LLD"]] if "LD_LLD" in os.environ else (
    [os.environ["ZIG"], "ld.lld"] if "ZIG" in os.environ else (
        ["ld.lld"] if shutil.which("ld.lld") else [ZIG, "ld.lld"]
    )
)
ARTIFACTS.mkdir(parents=True, exist_ok=True)

STOCK_BOOT_A_SHA = "8a7f406b56e6db22a910eef5370e9f2cbcf08a3e7e5be8fff6fbbe19a42058b8"
STOCK_KERNEL_A_SHA = "63eda65a09019d824e41258b8aa2e53333bfb7178e7fee93a8f86355a9b08fff"

protected = portable
if not portable:
    stage = json.loads((STAGE_DIR / "ios16-selector-stage.json").read_text())
    table = (STAGE_DIR / "ios16-selector-extents.bin").read_bytes()
    partition = stage.get("partition", "userdata")
    assert partition in {"userdata", "hakios16"}
    protected = partition == "hakios16"
    if protected:
        assert 0 < stage["partition_first_lba"] <= stage["partition_last_lba"] <= 0xffffffff
    assert struct.unpack_from("<4sIQ", table) == (b"XTBL", stage["extents"], stage["size"])
    assert len(table) == 16 + stage["extents"] * 32 and len(table) <= 0x10000
    assert 0 < stage["size"] <= 0x7000000 and stage["size"] % 4096 == 0

boot_args_file = Path(os.environ.get("IPOCOS_BOOT_PROFILE", str(PROJECT / "notes/full18-loader-v26-audio.json")))
args = json.loads(boot_args_file.read_text())["boot_args"]
if not portable:
    args = re.sub(r"epoch=\d+", f"epoch={int(time.time())}", args)


def compile_loader(slot_a: bool) -> tuple[bytes, bytes, bytes]:
    with tempfile.TemporaryDirectory(prefix="poco-ipocos-loader-") as scratch:
        work = Path(scratch)
        src = work / "loader"
        shutil.copytree(SOURCE, src)
        (work / "duchamp-kernel").symlink_to(SOURCE.parent / "duchamp-kernel", target_is_directory=True)
        for name in ("menu.h", "splash.h", "chain-ios16.h", "touch-picker.h", "animation-clock.h", "span-geometry.h"):
            shutil.copy2(HERE / name, src)
        shutil.copy2(FT_CORE_H, src / "hakios.ft_core.h")
        rle_path = work / "slowpoke.rle"
        font_path = work / "picker-font.bin"
        subprocess.run([sys.executable, HERE / "make-picker-font.py", "--font-bin", str(font_path), src / "picker-font.h"], check=True)
        sprite_args = ["--sprite", os.environ["IPOCOS_SPRITE"]] if "IPOCOS_SPRITE" in os.environ else []
        if portable and not sprite_args:
            from PIL import Image, ImageDraw

            sprite = work / "moon.png"
            moon = Image.new("RGBA", (448, 236))
            draw = ImageDraw.Draw(moon)
            draw.ellipse((126, 24, 322, 220), fill="#d7dfff")
            draw.ellipse((188, 8, 335, 155), fill=(0, 0, 0, 0))
            moon.save(sprite)
            sprite_args = ["--sprite", str(sprite)]
        subprocess.run([sys.executable, HERE / "make-slowpoke-sprite.py", *sprite_args,
                        "--rle-bin", str(rle_path), src / "slowpoke-sprite.h"], check=True)
        path = src / "duchamp_xnu.c"
        source = path.read_text()
        if protected:
            name_check = 'MTKUFS_BLOCK, "userdata", &ufs_part_first, &last) != 0'
            assert source.count(name_check) == 1
            if portable:
                config = "(const uint8_t *)LINK_ADDRESS + BOOT16_CONFIG_OFFSET"
                first = f"mtkufs_le64({config} + 8)"
                last = f"mtkufs_le64({config} + 16)"
            else:
                first = f'{stage["partition_first_lba"]}ULL'
                last = f'{stage["partition_last_lba"]}ULL'
            source = source.replace(name_check,
                'MTKUFS_BLOCK, "hakios16", &ufs_part_first, &last) != 0 || '
                f'ufs_part_first != {first} || last != {last}')

        start = "#ifdef XNU_INPUT_PROBE\n/* A byte over SPMI"
        assert source.count(start) == 1
        source = source.replace(start, "#if defined(XNU_INPUT_PROBE) || defined(XNU_BOOT_MENU)\n/* A byte over SPMI")

        start = "#define KPD_BASE 0x1c00e000ULL"
        assert source.count(start) == 1
        source = source.replace(start, "#endif\n\n#ifdef XNU_INPUT_PROBE\n" + start)

        start = "chain_android(uint64_t dtb, uint64_t field)"
        assert source.count(start) == 1
        source = source.replace(start, "chain_payload(uint64_t dtb, uint64_t source, uint64_t size)")
        source = source.replace("(chain_image_size(field) + 7ULL)", "(size + 7ULL)")
        source = source.replace("(uint64_t)_start + chain_image_offset(field), bytes", "source, bytes")
        source = source.replace(
            "chain_android(dtb, chain);",
            """chain_payload(dtb,
                (uint64_t)_start + chain_image_offset(chain), chain_image_size(chain));""",
        )

        start = "void duchamp_main(uint64_t dtb)"
        assert source.count(start) == 1
        source = source.replace(
            start,
            '#include "touch-picker.h"\n#include "splash.h"\n#include "chain-ios16.h"\n\n' + start,
        )

        start = "\tfbc.scale = 2;\n\n\t/* Draw solid verification banner */"
        assert source.count(start) == 1
        menu_hook = """
    if (can_reset && boot_wants_xnu(lk_boot_mode(dtb))) {
        unsigned selection = choose_system(dtb);
        if (selection == START_16) {
            fbc.silent = 1;
            start_ios16(dtb);
            fbc.silent = 0;
            fb_rect(0, 0, PANEL_W, PANEL_H, 0xff000000u);
            fbc.x = 16;
            fbc.y = 80;
            dbg_puts("iOS 16 could not be loaded. Entering recovery.\\n");
            dbg_delay_ms(1500);
            reset_to_recovery();
            for (;;) __asm__ volatile("wfe");
        }
        if (selection == START_ANDROID) {
#ifdef BOOT_SLOT_A
            plog_puts("\\niPocOS: entering stock Android kernel, DTB=");
            fbc.silent = 1;
            dbg_hex(dtb, 16);
            plog_puts(" image bytes=");
            dbg_dec_to_plog(chain_image_size(chain));
            plog_puts("\\n");
            __asm__ volatile("dsb sy" ::: "memory");
            chain_payload(dtb, (uint64_t)_start + chain_image_offset(chain), chain_image_size(chain));
#else
            plog_puts("\\nHAKIOS_REQUEST_STOCK_ANDROID_V1 ");
            dbg_dec_to_plog(dbg_ticks());
            plog_puts("\\n");
            __asm__ volatile("dsb sy" ::: "memory");
            fbc.silent = 1;
            dbg_puts("Android: switching via recovery.\\n");
            reset_to_recovery();
            for (;;) __asm__ volatile("wfe");
#endif
        }
        if (selection == START_RECOVERY)
            reset_to_recovery();
    }
"""
        source = source.replace(start, menu_hook + start)
        path.write_text(source)

        flags = [
            "--target=aarch64-linux-gnu", "-ffreestanding", "-nostdlib",
            "-fno-builtin", "-fno-stack-protector", "-fno-pic", "-fno-pie",
            "-mgeneral-regs-only", "-mstrict-align", "-Os", "-Wall", "-Wextra",
            "-DXNU_UFS_BRINGUP=1", "-DXNU_CORES=7", "-DLOADER_WATCH=1",
            "-DXNU_FULL_SCREEN=1", "-DXNU_RUN_LIMIT_S=0u", "-DXNU_UFS_ROOT=1",
            "-DIOS16_ONLY=1", "-DXNU_BOOT_MENU=1",
            f'-DXNU_BOOT_ARGS="{args}"',
        ]
        if slot_a:
            flags.append("-DBOOT_SLOT_A=1")
        if portable:
            flags.append(f"-DBOOT16_CONFIG_OFFSET={CONFIG_OFFSET:#x}u")
        else:
            flags.extend([f"-DBOOT16_SIZE={stage['size']}u", f"-DBOOT16_CRC={stage['crc32']}u"])
            if protected:
                size = (stage["partition_last_lba"] - stage["partition_first_lba"] + 1) * 4096
                flags.append(f"-DBOOT16_PARTITION_BYTES={size}ULL")
        if diagnose:
            flags.append("-DPICKER_ANDROID_ISOLATION=1")

        objects = []
        for name in ("start.S", "duchamp_xnu.c"):
            obj = str(work / (name + ".o"))
            subprocess.run(["clang", *flags, "-c", name, "-o", obj], cwd=src, check=True)
            objects.append(obj)
        loader_path = work / "loader.bin"
        subprocess.run(
            [*linker, "-T", src / "link.ld", "--build-id=none", "--oformat", "binary", *objects, "-o", loader_path],
            check=True,
        )
        loader = loader_path.read_bytes()
        assert len(loader) < 0x60000 and loader[0x38:0x3c] == b"ARMd"
        return loader, rle_path.read_bytes(), font_path.read_bytes()


def package_image(loader: bytes, slowpoke_rle: bytes, font_blob: bytes, kernel: bytes, original_header: bytes, part_size: int, out_path: Path) -> str:
    new_offset = 0x200000
    assert TABLE_OFFSET + len(table) <= SPRITE_OFFSET
    assert SPRITE_OFFSET + len(slowpoke_rle) <= FONT_OFFSET
    assert FONT_OFFSET + len(font_blob) < new_offset
    assert kernel[0x38:0x3c] == b"ARMd"
    blob = bytearray(new_offset) + kernel
    rounded = (len(blob) + 0x1fffff) & ~0x1fffff
    struct.pack_into("<QQIIQQ", blob, 0x10, rounded, 0x0a, new_offset, len(kernel), 0, 0)
    patched = loader[:0x10] + bytes(blob[0x10:0x38]) + loader[0x38:]
    patched = patched.ljust(0x60000, b"\0") + bytes(blob[0x60000:])
    patched = patched[:TABLE_OFFSET] + table + patched[TABLE_OFFSET + len(table):]
    patched = patched[:SPRITE_OFFSET] + slowpoke_rle + patched[SPRITE_OFFSET + len(slowpoke_rle):]
    patched = patched[:FONT_OFFSET] + font_blob + patched[FONT_OFFSET + len(font_blob):]
    assert patched[0x38:0x3c] == b"ARMd" and patched[new_offset + 0x38:new_offset + 0x3c] == b"ARMd"
    assert patched[SPRITE_OFFSET:SPRITE_OFFSET + len(slowpoke_rle)] == slowpoke_rle
    assert patched[FONT_OFFSET:FONT_OFFSET + len(font_blob)] == font_blob

    compressed = subprocess.check_output([LZ4, "-l", "-12", "-c"], input=patched)
    assert subprocess.check_output([LZ4, "-dc"], input=compressed) == patched
    assert len(compressed) <= part_size - 4096

    header = bytearray(original_header[:4096])
    struct.pack_into("<I", header, 8, len(compressed))
    image = (bytes(header) + compressed).ljust(part_size, b"\0")
    assert len(image) == part_size
    out_path.write_bytes(image)
    return hashlib.sha256(image).hexdigest()


if portable:
    template = make_template(*compile_loader(slot_a=True))
    output = ARTIFACTS / "ipocos-dualboot-selector.img"
    output.write_bytes(template)
    print(output, hashlib.sha256(template).hexdigest())
    sys.exit()

results = {}
manifest_path = ARTIFACTS / ("ipocos-isolation-hashes.json" if diagnose else "ipocos-paced-hashes.json")
if manifest_path.exists():
    results = json.loads(manifest_path.read_text())

if "--slot-a" in options:
    stock_path = Path(os.environ.get("IPOCOS_STOCK_BOOT", str(PROJECT / "backups/boot_a-android-selector.img")))
    stock_a = stock_path.read_bytes()
    assert hashlib.sha256(stock_a).hexdigest() == STOCK_BOOT_A_SHA
    assert stock_a[:8] == b"ANDROID!" and len(stock_a) == 64 * 1024 * 1024
    ksize, rsize = struct.unpack_from("<II", stock_a, 8)
    assert rsize == 0 and struct.unpack_from("<I", stock_a, 40)[0] == 4
    kernel_a = subprocess.check_output([LZ4, "-dc"], input=stock_a[4096:4096 + ksize])
    assert hashlib.sha256(kernel_a).hexdigest() == STOCK_KERNEL_A_SHA
    loader_a, rle_a, font_a = compile_loader(slot_a=True)
    out_a = ARTIFACTS / ("poco-ipocos-android-isolation.img" if diagnose else "poco-ipocos-paced-boot_a.img")
    sha_a = package_image(loader_a, rle_a, font_a, kernel_a, stock_a[:4096], len(stock_a), out_a)
    results["boot_a"] = {"path": str(out_a), "sha256": sha_a, "loader_bytes": len(loader_a), "stock_sha256": STOCK_BOOT_A_SHA}
    print("boot_a:", out_a, sha_a, f"(loader {len(loader_a)} B)")

if "--slot-b" in options:
    if "IPOCOS_RECOVERY_BOOT" in os.environ:
        recovery_path = Path(os.environ["IPOCOS_RECOVERY_BOOT"])
        expected = os.environ["IPOCOS_RECOVERY_SHA256"]
    else:
        recovery_path = PROJECT / "artifacts/poco-ios18-full-v27.img"
        expected = json.loads((PROJECT / "artifacts/full18-v27-manifest.json").read_text())["image_sha256"]
    base_b = recovery_path.read_bytes()
    assert len(base_b) == 64 << 20 and base_b[:8] == b"ANDROID!"
    assert hashlib.sha256(base_b).hexdigest() == expected
    ksize_b, rsize_b = struct.unpack_from("<II", base_b, 8)
    assert rsize_b == 0 and struct.unpack_from("<I", base_b, 40)[0] == 4
    blob_b = subprocess.check_output([LZ4, "-dc"], input=base_b[4096:4096 + ksize_b])
    loff, lsize = struct.unpack_from("<II", blob_b, 0x20)
    kernel_b = blob_b[loff:loff + lsize] if lsize else blob_b
    loader_b, rle_b, font_b = compile_loader(slot_a=False)
    out_b = ARTIFACTS / "poco-ipocos-paced-boot_b.img"
    sha_b = package_image(loader_b, rle_b, font_b, kernel_b, base_b[:4096], len(base_b), out_b)
    results["boot_b"] = {"path": str(out_b), "sha256": sha_b, "loader_bytes": len(loader_b)}
    print("boot_b:", out_b, sha_b, f"(loader {len(loader_b)} B)")

manifest_path.write_text(json.dumps(results, indent=2) + "\n")
