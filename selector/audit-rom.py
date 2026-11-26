#!/usr/bin/env python3
"""Read-only preflight for Android ROM ZIPs used on the dual-boot Poco."""
import argparse
from pathlib import PurePosixPath
import re
import struct
import zipfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("rom")
parser.add_argument("--device", help="Require this device codename in the OTA metadata")
parser.add_argument("--current-slot", choices=("a", "b"), help="Recovery's active slot before an A/B install")
args = parser.parse_args()
boot_names = {"boot", "init_boot", "vendor_boot", "recovery", "dtbo", "vbmeta", "vbmeta_system", "vbmeta_vendor"}
firmware_names = {"lk", "bootloader", "preloader", "preloader_raw", "tee", "gz", "logo"}
data_names = {"userdata", "metadata", "gpt", "partition", "partition-table", "hakios16"}
script_names = {"updater-script", "flash-all.sh", "flash_all.sh", "flash_all.bat",
                "flash_all_lock.sh", "flash_all_lock.bat", "android-info.txt"}
def fields(data):
    def varint(offset):
        value = 0
        for shift in range(0, 70, 7):
            if offset >= len(data):
                raise ValueError("truncated protobuf")
            byte = data[offset]
            offset += 1
            value |= (byte & 127) << shift
            if byte < 128:
                return value, offset
        raise ValueError("oversized varint")

    offset = 0
    while offset < len(data):
        tag, offset = varint(offset)
        wire = tag & 7
        if tag < 8:
            raise ValueError("invalid protobuf field")
        if wire == 0:
            value, offset = varint(offset)
            yield tag >> 3, value
            continue
        if wire == 2:
            length, offset = varint(offset)
        elif wire in (1, 5):
            length = {1: 8, 5: 4}[wire]
        else:
            raise ValueError("unsupported protobuf wire type")
        end = offset + length
        if end > len(data):
            raise ValueError("truncated protobuf field")
        if wire == 2:
            yield tag >> 3, data[offset:end]
        offset = end

def payload_partitions(file):
    # Android update_engine: CrAU v2, DeltaArchiveManifest.partitions = 13.
    header = file.read(24)
    if len(header) != 24:
        raise ValueError("truncated payload header")
    magic, version, length, _ = struct.unpack(">4sQQI", header)
    if magic != b"CrAU" or version != 2 or not 0 < length <= 64 << 20:
        raise ValueError("unrecognized payload header")
    manifest = file.read(length)
    if len(manifest) != length:
        raise ValueError("truncated payload manifest")
    partitions = []
    minor_version = 0
    for field, value in fields(manifest):
        if field == 12 and isinstance(value, int):
            minor_version = value
        if field == 13 and isinstance(value, bytes):
            partitions.extend(name.decode("ascii") for subfield, name in fields(value)
                              if subfield == 1 and isinstance(name, bytes))
    return sorted(set(partitions)), minor_version

findings = set()
with zipfile.ZipFile(args.rom) as rom:
    meta_path = "META-INF/com/android/metadata"
    metadata = {}
    meta_entries = [info for info in rom.infolist() if info.filename == meta_path]
    if len(meta_entries) == 1 and meta_entries[0].file_size <= 65536:
        lines = rom.read(meta_entries[0]).decode("utf-8").splitlines()
        metadata = dict(line.split("=", 1) for line in lines if "=" in line)
    elif meta_entries:
        findings.add("OTA metadata is duplicated or exceeds the supported size")
    devices = metadata.get("pre-device", "").split("|")
    if args.device and args.device not in devices:
        findings.add(f"Device mismatch or unknown target: expected {args.device}")
    if metadata:
        print("OTA target:", metadata.get("pre-device", "unknown"))
    if metadata.get("ota-type") == "AB" and args.current_slot:
        target_slot = "B" if args.current_slot == "a" else "A"
        print(f"A/B update from slot {args.current_slot.upper()}: expected destination Slot {target_slot}")
    for info in rom.infolist():
        name = PurePosixPath(info.filename).name.lower()
        if name == "payload.bin":
            try:
                with rom.open(info) as file:
                    partitions, minor_version = payload_partitions(file)
                if not partitions:
                    raise ValueError("no targets listed")
                print(f"{info.filename}: " + ", ".join(partitions))
                print("Payload:", "incremental" if minor_version else "full")
                if minor_version:
                    findings.add("Incremental OTA: compare installed source images with the required originals")
                for target in partitions:
                    base = target.removesuffix("_a").removesuffix("_b")
                    if base in firmware_names:
                        findings.add(f"{info.filename}: Firmware target {target}; validate against the ROM maintainer's procedure")
                    if base in boot_names | data_names:
                        findings.add(f"{info.filename}: updates {target}; verify the destination slot")
            except ValueError as error:
                findings.add(f"{info.filename}: cannot confirm target partitions ({error})")
        if name == "update-binary":
            findings.add(f"{info.filename}: examine actual installer partition targets")
        if name.endswith(".img"):
            target = name[:-4]
            if target.removesuffix("_a").removesuffix("_b") in boot_names | data_names | firmware_names:
                findings.add(f"{info.filename}: partition image present")
        if name in script_names:
            if info.file_size > 2 * 1024 * 1024:
                findings.add(f"{info.filename}: script too large for this preflight")
                continue
            with rom.open(info) as file:
                for number, raw in enumerate(file, 1):
                    line = raw.decode("utf-8", errors="replace")
                    if re.search(r"\b(boot(?:_[ab])?|init_boot(?:_[ab])?|vendor_boot(?:_[ab])?|"
                                 r"userdata|metadata|hakios16|gpt|lk(?:_[ab])?|preloader(?:_raw)?(?:_[ab])?|"
                                 r"mkfs|format|erase|fastboot -w)\b", line, re.I):
                        findings.add(f"{info.filename}:{number}: review boot/data operation")
for finding in sorted(findings):
    print(finding)
if not findings:
    print("No obvious boot/data targets in the filenames and recognized scripts.")
print("This report does not certify that the ROM preserves iOS or its picker.")
raise SystemExit(bool(findings))
