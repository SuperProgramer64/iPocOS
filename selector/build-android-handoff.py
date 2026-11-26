#!/usr/bin/env python3
"""Add iPocOS OrangeFox UI fixes and slot handoff service to init_boot_{a,b} ramdisks."""
import argparse
import hashlib
import json
import os
import shutil
from pathlib import Path
import stat
import struct
import subprocess
import tempfile
import xml.etree.ElementTree as ET

HERE = Path(__file__).resolve().parent
LAB = Path(os.environ.get("IPOCOS_WORKSPACE", "/path/to/ipocos18"))
FOX_UI = LAB / "logs/recovery-selector/fox-ui"
LZ4 = os.environ.get("LZ4", shutil.which("lz4") or "/usr/local/bin/lz4")

parser = argparse.ArgumentParser()
parser.add_argument("--fox-ui", type=Path, default=FOX_UI)
parser.add_argument("--protected-stage", type=Path)
parser.add_argument("--base", type=Path, default=LAB / "backups/init_boot_b-selector-original.img")
parser.add_argument("--out", type=Path, default=LAB / "artifacts/init_boot_b-ipocos.img")
parser.add_argument("--manifest", type=Path, default=LAB / "artifacts/ipocos-hashes.json")
parser.add_argument("--rc", type=Path, default=HERE / "init.recovery.service.base.rc")
args = parser.parse_args()

base = args.base.read_bytes()
assert base[:8] == b"ANDROID!" and len(base) == 8 * 1024 * 1024
kernel, length = struct.unpack_from("<II", base, 8)
assert not kernel and struct.unpack_from("<I", base, 40)[0] == 4
ramdisk = subprocess.check_output([LZ4, "-dc"], input=base[4096:4096 + length])


def align(offset):
    return (offset + 3) & ~3


def unpack(blob):
    at = 0
    while at < len(blob):
        header = blob[at:at + 110]
        assert header[:6] == b"070701"
        fields = [int(header[i:i + 8], 16) for i in range(6, 110, 8)]
        name = blob[at + 110:at + 109 + fields[11]].decode()
        start = align(at + 110 + fields[11])
        end = align(start + fields[6])
        assert start <= end <= len(blob)
        yield at, end, name, blob[start:start + fields[6]]
        if name == "TRAILER!!!":
            assert not any(blob[end:])
            return
        at = end
    raise ValueError("No CPIO trailer")


def entry(name, mode, data, inode):
    path = name.encode() + b"\0"
    fields = [inode, stat.S_IFREG | mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(path), 0]
    header = b"070701" + b"".join(f"{x:08x}".encode() for x in fields)
    result = header + path
    return result.ljust(align(len(result)), b"\0") + data.ljust(align(len(data)), b"\0")


original = list(unpack(ramdisk))
assert original[-1][2] == "TRAILER!!!"
rc_base = args.rc.read_bytes()
assert b"service recovery /system/bin/recovery" in rc_base
rc = rc_base + b"""
on boot
    start hakios_android_handoff
    start hakios_recovery_detect

service hakios_android_handoff /system/bin/sh /hakios-android-handoff.sh
    user root
    group root
    seclabel u:r:recovery:s0
    disabled
    oneshot

service hakios_recovery_detect /system/bin/sh /hakios-recovery-check.sh --publish
    user root
    group root
    seclabel u:r:recovery:s0
    disabled
    oneshot
"""

manifest_path = args.manifest
boot_a_ipocos_sha = "0" * 64
if manifest_path.exists():
    data = json.loads(manifest_path.read_text())
    if "boot_a" in data:
        boot_a_ipocos_sha = data["boot_a"]["sha256"]

handoff_script = (HERE / "android-handoff.sh").read_text().replace("__IPOCOS_BOOT_A_SHA__", boot_a_ipocos_sha).encode()

with tempfile.TemporaryDirectory(prefix="ipocos-fox-xml-") as tmp:
    tmp_dir = Path(tmp)
    univ_out = tmp_dir / "universal.xml"
    reboot_out = tmp_dir / "reboot.xml"
    subprocess.run(
        [
            "python3",
            str(HERE / "patch-fox-ios16.py"),
            str(args.fox_ui / "pages/universal.xml"),
            str(univ_out),
            str(args.fox_ui / "pages/reboot.xml"),
            str(reboot_out),
        ],
        check=True,
    )
    univ_bytes = univ_out.read_bytes()
    reboot_bytes = reboot_out.read_bytes()
    # Sanity checks
    r_root = ET.fromstring(reboot_bytes.decode())
    assert r_root.find(".//listitem[@name='iPocOS Boot Selector']") is not None
    assert r_root.find("./pages/page[@name='hakios_system_button']/action/action[@function='overlay']") is not None
    for text_el in r_root.findall("./pages/page[@name='reboot']/text"):
        t = text_el.find("text")
        if t is not None and t.text == "{@no_os_subtitle}":
            assert any(c.get("var1") == "tw_active_slot" and c.get("op") == "!=" and c.get("var2") == "B" for c in text_el.findall("condition"))

adds = {
    "init.recovery.service.rc": (0o644, rc),
    "hakios-android-handoff.sh": (0o755, handoff_script),
    "hakios-recovery-check.sh": (0o755, (HERE / "fox-detect-ios16.sh").read_bytes()),
    "twres/pages/universal.xml": (0o644, univ_bytes),
    "twres/pages/reboot.xml": (0o644, reboot_bytes),
}
if args.protected_stage:
    stage = json.loads(args.protected_stage.read_text())
    assert stage["partition"] == "hakios16"
    capacity = (stage["partition_last_lba"] - stage["partition_first_lba"] + 1) * 4096
    offsets = [stage[name] for name in ("boot_offset_bytes", "system_offset_bytes",
                                      "data_offset_bytes", "data_marker_offset_bytes")]
    assert offsets == sorted(set(offsets)) and all(0 < n <= capacity - 4096 and n % 4096 == 0 for n in offsets)
    config = " ".join(str(n) for n in [capacity, *offsets]).encode() + b"\n"
    adds["hakios-protected-volumes"] = (0o644, config)
assert not (set(adds) & {item[2] for item in original})
trailer = original[-1][0]
patched = ramdisk[:trailer] + b"".join(
    entry(n, m, d, 200000 + i) for i, (n, (m, d)) in enumerate(adds.items())
) + ramdisk[trailer:]
parsed = list(unpack(patched))
assert parsed[:-(len(adds) + 1)] == original[:-1]
for name, (_, expected) in adds.items():
    assert next(item[3] for item in parsed if item[2] == name) == expected
compressed = subprocess.check_output([LZ4, "-l", "-12", "-c"], input=patched)
assert subprocess.check_output([LZ4, "-dc"], input=compressed) == patched
assert len(compressed) <= len(base) - 4096
header = bytearray(base[:4096])
struct.pack_into("<I", header, 12, len(compressed))
result = (bytes(header) + compressed).ljust(len(base), b"\0")
args.out.write_bytes(result)
print(args.out, hashlib.sha256(result).hexdigest())
