#!/usr/bin/env python3
"""Interactive dualboot installer for a POCO X6 Pro with compatible Recovery."""
import argparse
from contextlib import contextmanager
import fcntl
import gzip
import hashlib
import json
import lzma
import os
import plistlib
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path
import importlib.util
import zipfile

from tools import ipsw_build

ROOT = Path(__file__).resolve().parent
SELECTOR = ROOT / "selector"
BLOCK = 4096
BOOT_BYTES = 64 << 20
VBMETA_BYTES = 64 << 10
CHUNK = 4 << 20
GPT_ORDER = ("backup-table", "backup-header", "primary-table", "primary-header")

spec = importlib.util.spec_from_file_location("protected_layout", SELECTOR / "prepare-protected-layout.py")
gpt = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gpt)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def input_path(value):
    value = value.strip()
    require(bool(value), "Enter a path.")
    if value[0] in ("'", '"') or "\\ " in value:
        parts = shlex.split(value)
        require(len(parts) == 1, "Enter a single path.")
        value = parts[0]
    return Path(value).expanduser()


def ask_path(label):
    return input_path(input(f"{label}\n> ")).resolve()


def optional_image(label):
    value = input(f"{label}\n> ").strip()
    if not value:
        return None
    path = input_path(value).resolve()
    expected = input("SHA-256 from the release's SHA256SUMS file\n> ").strip().lower()
    require(re.fullmatch(r"[0-9a-f]{64}", expected) and measure(path)[0] == expected,
            "The image does not match the expected SHA-256.")
    return path, expected


def read_json(path):
    return json.loads(path.read_text())


def save_json(path, content):
    temp = path.with_suffix(".tmp")
    temp.write_text(json.dumps(content, indent=2) + "\n")
    temp.replace(path)


def open_image(path):
    return gzip.open(path, "rb") if path.suffix == ".gz" else path.open("rb")


def measure(path, expected=None, hfs=False):
    sha = hashlib.sha256()
    size = 0
    with open_image(path) as image:
        while chunk := image.read(CHUNK):
            if hfs and size == 0:
                require(chunk[1024:1026] in (b"H+", b"HX"), "Data must be an HFS+ image.")
            size += len(chunk)
            require(expected is None or size <= expected, f"Image is too large: {path.name}")
            sha.update(chunk)
    require(size > 0 and (expected is None or size == expected), f"Unexpected image size: {path.name}")
    return sha.hexdigest(), size


def stream_image(source, destination, size, digest, *, compressed=False, progress=None):
    incoming = hashlib.sha256()
    sent = 0
    remaining = size
    next_update = time.monotonic() + 10
    while remaining:
        chunk = source.read(min(CHUNK, remaining))
        require(bool(chunk), "Incomplete input image.")
        incoming.update(chunk)
        packet = gzip.compress(chunk, compresslevel=1, mtime=0) if compressed else chunk
        written = destination.write(packet)
        require(written == len(packet), "Incomplete USB write.")
        sent += written
        remaining -= len(chunk)
        if progress and time.monotonic() >= next_update:
            progress(size - remaining, size, sent)
            next_update = time.monotonic() + 10
    require(not source.read(1) and incoming.hexdigest() == digest, "Input image contents changed.")
    return sent


def recovery_write_command(node, offset, size, *, compressed):
    dd = (f"dd of={shlex.quote(node)} bs=4M iflag=count_bytes count={size} "
          f"oflag=seek_bytes seek={offset} conv=notrunc,fsync")
    if compressed:
        return "set -o pipefail && gzip -dc | " + dd
    return dd


def validate_ranges(stage, capacity):
    pairs = [
        (stage["boot_offset_bytes"], stage["size"]),
        (stage["system_offset_bytes"], stage["system_size_bytes"]),
        (stage["data_offset_bytes"], stage["data_size_bytes"]),
    ]
    end = BLOCK
    for offset, size in pairs:
        require(end <= offset and size > 0 and offset % BLOCK == size % BLOCK == 0
                and offset + size <= capacity, "Invalid or overlapping iOS ranges.")
        end = offset + size
    require(stage["data_marker_offset_bytes"] == end - BLOCK, "The Data marker must be in the final sector.")
    return pairs


def boot_content(path):
    require(path.stat().st_size == BOOT_BYTES, "The boot image must be 64 MiB.")
    with path.open("rb") as image:
        header = image.read(BLOCK)
        kernel, ramdisk = struct.unpack_from("<II", header, 8)
        end = BLOCK + kernel
        require(header[:8] == b"ANDROID!" and struct.unpack_from("<I", header, 40)[0] == 4
                and not ramdisk and 0 < kernel and end <= BOOT_BYTES - BLOCK,
                "A compatible boot v4 image is required.")
        contents = image.read(kernel)
        image.seek(-64, os.SEEK_END)
        footer = image.read(64)
    signed = footer[:4] == b"AVBf"
    if signed:
        _, major, _, original, offset, size = struct.unpack_from(">4sIIQQQ", footer)
        require(major == 1 and end <= original <= offset and size > 0
                and offset + size <= BOOT_BYTES - 64, "The AVB footer or boot image length is invalid.")
    return header, contents, signed


class BusyPartition(ValueError):
    pass


class Recovery:
    def __init__(self, serial):
        self.adb = [os.environ.get("ADB", "adb"), "-s", serial]

    def run(self, *args, timeout=45):
        return subprocess.check_output([*self.adb, *args], timeout=timeout)

    def shell(self, command, timeout=45):
        return self.run("shell", "-T", command, timeout=timeout).decode().strip()

    def node(self, name):
        require(name in ("userdata", "hakios16", "boot_b", "vbmeta_b"), "Unknown partition.")
        target = self.shell(f"readlink -f /dev/block/by-name/{name}")
        require(re.fullmatch(r"/dev/block/sd[a-z]+[0-9]+", target), f"Invalid block device for {name}.")
        require(self.shell(f"test -b {target} && echo yes") == "yes", f"Missing partition {name}.")
        return target

    def identify(self):
        require(self.run("get-state").strip() == b"recovery", "The device must be in Recovery.")
        require(self.shell("getprop ro.product.device") == "duchamp", "A POCO X6 Pro (duchamp) is required.")
        require(self.shell("id -u") == "0", "Recovery must provide root ADB access.")
        self.userdata = self.node("userdata")
        self.disk = self.userdata.rstrip("0123456789")
        block_dir = f"/sys/class/block/{Path(self.disk).name}"
        require(int(self.shell(f"cat {block_dir}/queue/logical_block_size")) == BLOCK,
                "This profile requires UFS with 4096-byte logical sectors.")
        self.blocks = int(self.shell(f"blockdev --getsize64 {self.disk}")) // BLOCK

    def read(self, node, offset, length):
        require(offset % BLOCK == length % BLOCK == 0, "Unaligned read.")
        data = self.run("exec-out", f"dd if={node} bs={BLOCK} skip={offset//BLOCK} count={length//BLOCK} 2>/dev/null")
        require(len(data) == length, "Incomplete read from Recovery.")
        return data

    def snapshot(self):
        primary = self.read(self.disk, BLOCK, BLOCK)
        backup = self.read(self.disk, (self.blocks - 1) * BLOCK, BLOCK)
        first, last = gpt.parse_header(primary), gpt.parse_header(backup)
        require(first[:2] == (1, self.blocks - 1) and last[:2] == (self.blocks - 1, 1),
                "GPT headers are at unexpected locations.")
        result = {"primary-header": primary, "backup-header": backup}
        for name, header in (("primary-table", first), ("backup-table", last)):
            lba, count, entry, crc = header[5:]
            size = count * entry
            require(0 < size <= 1 << 20 and 0 < lba < self.blocks, "GPT table is out of range.")
            blob = self.read(self.disk, lba * BLOCK, ((size + BLOCK - 1) // BLOCK) * BLOCK)
            require(zlib.crc32(blob[:size]) == crc, "GPT table CRC mismatch.")
            result[name] = blob
        return result

    def unmount_data(self):
        self.shell("sync")
        for mountpoint in ("/data", "/metadata"):
            try:
                self.shell(f"twrp unmount {mountpoint}")
            except subprocess.CalledProcessError:
                # Recovery may report a failure when a mountpoint is already unmounted.
                # The block devices and the current mount table decide whether we can proceed.
                pass
        for attempt in range(6):
            try:
                self.check_unmounted(self.userdata, data=True)
            except BusyPartition:
                if attempt == 5:
                    raise
                time.sleep(1)
            else:
                return

    def check_unmounted(self, node, data=False):
        label = Path(node).name
        path = f"/sys/class/block/{label}"
        device = self.shell(f"cat {path}/dev")
        require(re.fullmatch(r"[0-9]+:[0-9]+", device), f"Could not identify {label} in Recovery.")
        holders = self.shell(f"ls -A {path}/holders").split()
        details = []
        for holder in holders:
            detail = holder
            if re.fullmatch(r"dm-[0-9]+", holder):
                try:
                    name = self.shell(f"cat /sys/class/block/{holder}/dm/name")
                except subprocess.CalledProcessError:
                    name = ""
                if name:
                    detail += f" ({name})"
            details.append(detail)
        mount_roots = ("/data", "/sdcard", "/metadata") if data else ()
        active = []
        for line in self.shell("cat /proc/self/mountinfo").splitlines():
            _, _, source, _, mountpoint, *_ = line.split()
            if source == device or any(mountpoint == root or mountpoint.startswith(root + "/")
                                       for root in mount_roots):
                active.append(mountpoint)
        if active or details:
            status = ["mounts: " + ", ".join(active)] if active else []
            if details:
                status.append("block devices: " + ", ".join(details))
            partition = f"userdata ({label})" if data else label
            retry = (" Restart into OrangeFox, cancel the Data password prompt, leave Data and Metadata unmounted, "
                     "and keep MTP off. Then reopen the installer with the same work folder.") if data else ""
            raise BusyPartition(f"Recovery still has {partition} in use. {'; '.join(status)}.{retry}")

    def range_sha(self, node, offset, size):
        require(offset % BLOCK == size % BLOCK == 0, "Unaligned verification range.")
        line = self.shell(f"set -o pipefail; dd if={node} bs=4M iflag=skip_bytes,count_bytes "
                          f"skip={offset} count={size} status=none | sha256sum", timeout=7200)
        digest = line.split()[0]
        require(re.fullmatch(r"[0-9a-f]{64}", digest), "Invalid SHA-256 from Recovery.")
        return digest

    def supports_gzip(self):
        sample = gzip.compress(b"iPo") + gzip.compress(b"cOS")
        try:
            output = subprocess.check_output(
                [*self.adb, "shell", "-T", "set -o pipefail && gzip -dc"],
                input=sample, stderr=subprocess.DEVNULL, timeout=10,
            )
        except (OSError, subprocess.SubprocessError):
            return False
        return output == b"iPocOS"

    def write(self, path, node, offset, size, digest, *, compressed=False):
        require(offset % BLOCK == size % BLOCK == 0, "Unaligned write.")
        require(0 <= offset < offset + size <= int(self.shell(f"blockdev --getsize64 {node}")),
                "Write extends beyond its partition.")
        method = " (compressed over USB)" if compressed else ""
        print(f"Writing {path.name}{method}...", flush=True)
        command = recovery_write_command(node, offset, size, compressed=compressed)

        def progress(done, total, sent):
            print(f"  {done * 100 // total}% processed · {sent / (1 << 20):.0f} MiB sent over USB", flush=True)

        with open_image(path) as source, subprocess.Popen(
            [*self.adb, "shell", "-T", command], stdin=subprocess.PIPE
        ) as process:
            try:
                sent = stream_image(source, process.stdin, size, digest, compressed=compressed, progress=progress)
                process.stdin.close()
                require(process.wait(timeout=120) == 0, "ADB failed during the write.")
            except BaseException:
                process.kill()
                raise
        if compressed:
            print(f"Sent {sent / (1 << 20):.0f} MiB of {size / (1 << 20):.0f} MiB over USB.", flush=True)
        print(f"Checking {path.name} on the phone (SHA-256)...", flush=True)
        require(self.range_sha(node, offset, size) == digest, f"Readback verification failed for {path.name}.")


def gpt_files(folder):
    return {name: (folder / (name + ".bin")).read_bytes() for name in GPT_ORDER}


def snapshot_and_plan(device, work):
    device.identify()
    origin = work / "gpt-original"
    require(not origin.exists(), "This directory already contains a GPT backup. Use a new directory.")
    data = device.snapshot()
    mbr = device.read(device.disk, 0, BLOCK)
    origin.mkdir()
    for name, blob in {**data, "mbr": mbr}.items():
        (origin / (name + ".bin")).write_bytes(blob)
    proposal = work / "gpt-propuesto"
    subprocess.run([sys.executable, str(SELECTOR / "prepare-protected-layout.py"),
                    str(origin), str(proposal)], check=True)


def build_images(work):
    template = optional_image("Drop ipocos-dualboot-selector.img here, or press Enter to build from source.")
    boot = ask_path("Drop your compatible iOS 16 boot payload (.bin).")
    boot_check = input("SHA-256 of your local port payload. Press Enter for the archived build's hash.\n> ").strip().lower()
    system = ask_path("Drop the iOS 16 System APFS.")
    data = ask_path("Drop the iOS 16 Data HFS+ (raw or .gz).")
    stock_b = ask_path("Drop the original 64 MiB boot_b from your slot B Android ROM.")
    check = input("Original boot_b SHA-256 from a trusted backup or source\n> ").strip().lower()
    stage_images(work, template, boot, boot_check, system, data, stock_b, check)


def stage_images(work, template, boot, boot_check, system, data, stock_b, check, *, accepts_unsigned=False):
    require(measure(stock_b, BOOT_BYTES)[0] == check, "Original boot_b SHA-256 mismatch.")
    _, _, signed = boot_content(stock_b)
    images = work / "imagenes"
    stage_dir = work / "ios16-stage"
    if stage_dir.exists():
        require(accepts_unsigned and not (work / "inputs.json").exists(),
                "This work folder already has a staged installation.")
        shutil.rmtree(stage_dir)
    stage_command = [sys.executable, str(SELECTOR / "prepare-ios16-volume.py"),
                     str(work / "gpt-propuesto/layout.json"), str(boot), str(system), str(stage_dir)]
    if boot_check:
        stage_command.extend(["--payload-sha256", boot_check])
    subprocess.run(stage_command, check=True)
    stage = read_json(stage_dir / "ios16-selector-stage.json")
    capacity = (stage["partition_last_lba"] - stage["partition_first_lba"] + 1) * BLOCK
    validate_ranges(stage, capacity)
    print("Verifying all of System and Data. Data verification may take several minutes.", flush=True)
    system_sha, _ = measure(system, stage["system_size_bytes"])
    data_sha, _ = measure(data, stage["data_size_bytes"], hfs=True)
    images.mkdir(exist_ok=True)
    if template is None:
        env = {**os.environ, "IPOCOS_WORKSPACE": str(ROOT), "IPOCOS_OUTPUT_DIR": str(images)}
        subprocess.run([sys.executable, str(SELECTOR / "build-splash.py"), "--portable-template"],
                       env=env, check=True)
        path = images / "ipocos-dualboot-selector.img"
        template = path, measure(path)[0]
    path, template_sha = template
    dest = images / "boot_b-candidato.img"
    subprocess.run([sys.executable, str(SELECTOR / "portable_boot.py"), str(path),
                    str(stock_b), str(stage_dir), str(dest), "--stock-sha256", check,
                    "--template-sha256", template_sha], check=True)
    save_json(work / "inputs.json", {
        "system": str(system), "system_sha": system_sha, "data": str(data), "data_sha": data_sha,
        "stock_b_sha": check, "stock_has_avb_footer": signed, "accepts_unsigned": accepts_unsigned,
        "stage_sha": stage["sha256"],
        "candidate": str(dest), "candidate_sha": measure(dest, BOOT_BYTES)[0],
    })
    print(f"Candidate boot_b: {dest}")
    if signed and not accepts_unsigned:
        print("If your ROM requires a signature for modified boot images, use its trusted AVB chain.")


def connected_recovery():
    adb = os.environ.get("ADB", "adb")
    require(shutil.which(adb), "Install Android Platform Tools (ADB) using the quick start.")
    rows = subprocess.check_output([adb, "devices"], text=True).splitlines()
    serials = [row.split()[0] for row in rows if re.fullmatch(r"[A-Za-z0-9_.:-]+\s+recovery", row.strip())]
    require(len(serials) == 1, "Connect exactly one POCO in OrangeFox with ADB enabled.")
    device = Recovery(serials[0])
    device.identify()
    return device


def prepare_guided_selector(device, work):
    firmware = work / "firmware"
    if not (work / "gpt-original").exists():
        snapshot_and_plan(device, work)
    check_plan(device, work, "gpt-original")
    backup = work / "boot_b-original.img"
    node = device.node("boot_b")
    require(int(device.shell(f"blockdev --getsize64 {node}")) == BOOT_BYTES, "Unexpected boot_b size.")
    stock_sha = device.range_sha(node, 0, BOOT_BYTES)
    if not backup.exists():
        candidate = backup.with_suffix(".part")
        with candidate.open("wb") as target:
            subprocess.run([*device.adb, "exec-out", f"dd if={node} bs=4M count=16"], stdout=target,
                           check=True, timeout=120)
        require(measure(candidate, BOOT_BYTES)[0] == stock_sha, "Could not save a verified boot_b backup.")
        candidate.replace(backup)
    require(measure(backup, BOOT_BYTES)[0] == stock_sha, "The saved Android boot_b belongs to another installation.")
    bind_guided_selector(work, firmware, backup, stock_sha)


def bind_guided_selector(work, firmware, backup, stock_sha):
    tool = os.environ.get("LZ4") or shutil.which("lz4")
    require(tool, "Install lz4 with your package manager.")
    spec = importlib.util.spec_from_file_location("portable_boot", SELECTOR / "portable_boot.py")
    portable = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(portable)
    _, kernel = portable.unpack(backup, tool)
    core = lzma.decompress((ipsw_build.KIT / "duchamp-core.xz").read_bytes())
    overlay = (firmware / "redwood.apfs").read_bytes()
    system = firmware / "system.apfs"
    with system.open("rb") as stream:
        header = stream.read(BLOCK)
    payload = ipsw_build.assemble_payload(core, overlay, kernel, header, system.stat().st_size)
    boot = firmware / "duchamp.bin"
    boot.write_bytes(payload)
    template = firmware / "selector.img"
    stage_images(work, (template, measure(template)[0]), boot, hashlib.sha256(payload).hexdigest(),
                 system, firmware / "data.hfs", backup, stock_sha, accepts_unsigned=True)


def unlocked_bootloader(device):
    flash = device.shell("getprop ro.boot.flash.locked")
    vbmeta = device.shell("getprop ro.boot.vbmeta.device_state")
    return flash != "1" and vbmeta != "locked" and (flash == "0" or vbmeta == "unlocked")


def boot_needs_signature(has_footer, *, unlocked, accepts_unsigned):
    return has_footer and not (unlocked and accepts_unsigned)


def guided_install(work, *, unsigned_slot_b=False):
    device = connected_recovery()
    require(unlocked_bootloader(device),
            "OrangeFox did not confirm the bootloader is unlocked. Check the state in Fastboot before proceeding.")
    if not (work / "inputs.json").is_file():
        prepare_guided_selector(device, work)
    avb = prepare_slot_b_vbmeta(device, work) if unsigned_slot_b else None
    select_boot(work, device, avb=avb)
    check_recovery_format(device)
    original_gpt = device.snapshot() == gpt_files(work / "gpt-original")
    needs_format = not (work / "android-formateado").is_file()
    if original_gpt and (work / "formato-iniciado").exists():
        raise ValueError("The phone has the original GPT after formatting began. Check the saved partition tables.")
    if not original_gpt:
        target_nodes(device, work, load_layout(work))
    if original_gpt or needs_format:
        print("Checking that OrangeFox has released userdata before changing the disk.", flush=True)
        device.unmount_data()
    print(f"Keep an external copy of {work / 'gpt-original'} and {work / 'boot_b-original.img'}.")
    print("The clean install repartitions the phone and erases Android user data.")
    confirm("INSTALL AND ERASE ANDROID")
    if original_gpt:
        change_gpt(device, work, confirmed=True, avb=avb)
        wait_for_recovery_layout(device, work)
    if not (work / "android-formateado").is_file():
        format_android(device, work, confirmed=True)
    if not (work / "ios-verificado").is_file():
        install_ios(device, work, confirmed=True)
    install_selector(device, work, confirmed=True, avb=avb)
    if avb:
        apply_slot_b_vbmeta(device, avb)
    if input("Type BOOT to select slot B and reboot, or press Enter to stay in OrangeFox.\n> ").strip() == "BOOT":
        require(device.shell("command -v bootctl"), "Select slot B in OrangeFox, then reboot.")
        device.shell("bootctl set-active-boot-slot 1")
        require(device.shell("bootctl get-active-boot-slot") == "1", "Could not verify slot B. Stay in OrangeFox.")
        device.run("reboot")


def prepared(work):
    layout = load_layout(work)
    inputs = read_json(work / "inputs.json")
    stage_path = work / "ios16-stage"
    stage = read_json(stage_path / "ios16-selector-stage.json")
    part = layout["ios"]
    require(stage["partition"] == "hakios16" and stage["partition_first_lba"] == part["first_lba"]
            and stage["partition_last_lba"] == part["last_lba"], "The iOS map does not match the GPT.")
    ranges = validate_ranges(stage, part["bytes"])
    payload = stage_path / "ios16-protected.bin"
    marker = stage_path / "ios16-data-marker.bin"
    require(measure(payload, stage["size"])[0] == stage["sha256"] == inputs["stage_sha"],
            "The iOS payload used to build the selector has changed.")
    rows = [(payload, *ranges[0], stage["sha256"]),
            (Path(inputs["system"]), *ranges[1], inputs["system_sha"]),
            (Path(inputs["data"]), *ranges[2], inputs["data_sha"]),
            (marker, stage["data_marker_offset_bytes"], BLOCK, measure(marker, BLOCK)[0])]
    return layout, inputs, rows


def vbmeta_auxiliary(data):
    require(len(data) >= 256 and data[:4] == b"AVB0", "Invalid vbmeta header.")
    auth_size, aux_size = struct.unpack_from(">QQ", data, 12)
    start = 256 + auth_size
    require(start + aux_size <= len(data), "Truncated vbmeta data.")
    return data[start:start + aux_size]


def chained_boot_key(data, *, include_disabled=False):
    auxiliary = vbmeta_auxiliary(data)
    flags, = struct.unpack_from(">I", data, 120)
    if flags & 2 and not include_disabled:  # AVB_VBMETA_IMAGE_FLAGS_VERIFICATION_DISABLED
        return None
    at, length = struct.unpack_from(">QQ", data, 96)
    end = at + length
    require(end <= len(auxiliary), "Invalid vbmeta descriptor bounds.")
    expected = None
    while at < end:
        require(end - at >= 16, "Invalid vbmeta descriptor header.")
        tag, length = struct.unpack_from(">QQ", auxiliary, at)
        following = at + 16 + length
        require(following <= end and length % 8 == 0, "Invalid vbmeta descriptor length.")
        if tag == 4:  # AVB_DESCRIPTOR_TAG_CHAIN_PARTITION
            require(length >= 76, "Invalid chained vbmeta descriptor.")
            name_size, key_size = struct.unpack_from(">II", auxiliary, at + 20)
            name_start = at + 92
            key_start = name_start + name_size
            key_end = key_start + key_size
            require(key_size and key_end <= following, "Invalid chained vbmeta key.")
            if auxiliary[name_start:key_start] == b"boot":
                require(expected is None, "Duplicate boot chain in vbmeta_b.")
                expected = auxiliary[key_start:key_end]
        at = following
    return expected


def slot_b_boot_key(device):
    node = device.node("vbmeta_b")
    return chained_boot_key(device.read(node, 0, VBMETA_BYTES))


def boot_avb_key(path):
    # Caller has already checked that this image's footer is within boot_b.
    with path.open("rb") as stream:
        stream.seek(-64, os.SEEK_END)
        offset, size = struct.unpack_from(">QQ", stream.read(64), 20)
        require(size <= VBMETA_BYTES, "The boot AVB metadata exceeds 64 KiB.")
        stream.seek(offset)
        metadata = stream.read(size)
    auxiliary = vbmeta_auxiliary(metadata)
    start, size = struct.unpack_from(">QQ", metadata, 64)
    require(size and start + size <= len(auxiliary), "Invalid boot AVB key.")
    return auxiliary[start:start + size]


def slot_b_vbmeta_for_selector(original, stock_boot_key):
    require(chained_boot_key(original, include_disabled=True) == stock_boot_key and stock_boot_key,
            "The vbmeta_b chain does not match the original boot_b key.")
    patched = bytearray(original)
    flags, = struct.unpack_from(">I", original, 120)
    struct.pack_into(">I", patched, 120, flags | 2)  # Same change as fastboot --disable-verification.
    return bytes(patched)


def verify_slot_b_backups(work):
    inputs = read_json(work / "inputs.json")
    stock = work / "boot_b-original.img"
    require(measure(stock, BOOT_BYTES)[0] == inputs["stock_b_sha"], "The original boot_b backup does not match.")
    require(boot_content(stock)[2], "The original boot_b has no signed AVB chain to match.")
    return stock


def prepare_slot_b_vbmeta(device, work):
    require(unlocked_bootloader(device), "OrangeFox must confirm the bootloader is unlocked.")
    stock = verify_slot_b_backups(work)
    node = device.node("vbmeta_b")
    size = int(device.shell(f"blockdev --getsize64 {node}"))
    require(VBMETA_BYTES <= size <= 16 << 20 and size % BLOCK == 0, "Unexpected vbmeta_b partition size.")
    live = device.read(node, 0, size)
    original = work / "vbmeta_b-original.img"
    patched = work / "vbmeta_b-ipocos.img"
    backup = original.read_bytes() if original.exists() else live
    replacement = slot_b_vbmeta_for_selector(backup, boot_avb_key(stock))
    require(live in (backup, replacement), "The phone's vbmeta_b differs from this work folder.")
    if not original.exists():
        require(replacement != live, "Slot B AVB is already disabled. Use the normal installer for this setup.")
        temp = original.with_suffix(".part")
        temp.write_bytes(live)
        temp.replace(original)
    temp = patched.with_suffix(".part")
    temp.write_bytes(replacement)
    temp.replace(patched)
    print("This mode disables Android Verified Boot verification on slot B. The backup is in", original)
    return original, patched


def apply_slot_b_vbmeta(device, avb):
    require(unlocked_bootloader(device), "OrangeFox must confirm the bootloader is unlocked.")
    original, patched = avb
    old, size = measure(original)
    new, _ = measure(patched, size)
    node = device.node("vbmeta_b")
    require(int(device.shell(f"blockdev --getsize64 {node}")) == size, "The vbmeta_b size changed.")
    current = device.range_sha(node, 0, size)
    if current == new:
        print("Slot B vbmeta is already verified.")
        return
    require(current == old, "The phone's vbmeta_b changed before the write.")
    try:
        device.write(patched, node, 0, size, new)
    except (Exception, KeyboardInterrupt):
        device.write(original, node, 0, size, old)
        print("The original vbmeta_b was restored and verified.")
        raise


def repair_slot_b(work):
    device = connected_recovery()
    layout, inputs, rows = prepared(work)
    nodes = target_nodes(device, work, layout)
    require((work / "ios-verificado").is_file(), "The work folder must contain a completed iOS install.")
    for _, offset, size, digest in (rows[0], rows[3]):
        require(device.range_sha(nodes["ios"], offset, size) == digest, "The installed iOS payload or marker differs.")
    node = device.node("boot_b")
    require(device.range_sha(node, 0, BOOT_BYTES) == inputs["candidate_sha"],
            "The matching unsigned selector must already be installed on boot_b.")
    avb = prepare_slot_b_vbmeta(device, work)
    confirm("REPAIR SLOT B")
    apply_slot_b_vbmeta(device, avb)
    print("Slot B repair verified. In OrangeFox, select slot B and reboot to the selector.")


def select_boot(work, device=None, *, avb=None):
    inputs = read_json(work / "inputs.json")
    candidate = Path(inputs["candidate"])
    require(measure(candidate, BOOT_BYTES)[0] == inputs["candidate_sha"], "The candidate boot_b has changed.")
    record = work / "boot-b-final.json"
    previous = read_json(record) if record.is_file() else None
    has_footer = inputs.get("stock_has_avb_footer", inputs.get("avb_required", False))
    accepts_unsigned = inputs.get("accepts_unsigned", False)
    unlocked = accepts_unsigned and device is not None and unlocked_bootloader(device)
    expected_key = slot_b_boot_key(device) if device is not None else None
    if avb:
        require(unlocked, "The unsigned slot B option requires an unlocked bootloader and the guided installer.")
        require(not previous or previous["sha256"] == inputs["candidate_sha"],
                "This work folder has a different final selector. Keep its existing verification settings.")
        final = candidate
        expected_key = None
    elif previous:
        final = Path(previous["path"])
    elif expected_key is not None:
        print("Slot B has an active AVB chain and requires a trusted AVB signature for boot_b.")
        choice = input("Type SIGN if you have a compatible signed image, or press Enter to stop.\n> ").strip().upper()
        require(choice == "SIGN", "Installation stopped before changing partitions. Keep using your working slot.")
        final = ask_path("Drop the boot_b signed with the key trusted by slot B.")
    elif has_footer or unlocked:
        choice = "SIGN"
        if unlocked:
            print("Android Verified Boot (AVB) checks boot images. Your bootloader is unlocked.")
            print("If your ROM accepts custom boot images without an AVB signature, press Enter.")
            choice = input("If your ROM requires a trusted AVB signature, type SIGN.\n> ").strip().upper()
            require(choice in ("", "SIGN"), "Choose Enter or SIGN to continue.")
        if choice == "SIGN":
            final = ask_path("Drop the boot_b signed with your ROM's trusted AVB key.")
        else:
            final = candidate
    else:
        final = candidate
    candidate_header, candidate_kernel, _ = boot_content(candidate)
    final_header, final_kernel, signed = boot_content(final)
    require(final_header == candidate_header and final_kernel == candidate_kernel,
            "The final boot_b differs from the generated selector.")
    require(expected_key is None or signed,
            "Slot B requires a trusted AVB signature. This selector has no AVB signature.")
    if expected_key is not None:
        require(boot_avb_key(final) == expected_key,
                "This selector's AVB key does not match the key expected by slot B.")
    require(signed or not boot_needs_signature(has_footer, unlocked=unlocked,
                                               accepts_unsigned=accepts_unsigned),
            "Supply a boot image signed by your ROM's trusted AVB chain.")
    digest = measure(final, BOOT_BYTES)[0]
    if previous and not avb:
        require(digest == previous["sha256"], "The final boot_b has changed since the initial checks.")
    else:
        if signed:
            key = ask_path("Drop your ROM's public AVB verification key (PEM).")
            avbtool = os.environ.get("AVBTOOL") or shutil.which("avbtool")
            require(avbtool, "Install avbtool or set AVBTOOL to its path.")
            command = [sys.executable, avbtool] if avbtool.endswith(".py") else [avbtool]
            with tempfile.TemporaryDirectory(prefix="ipocos-avb-") as temp:
                named = Path(temp) / "boot.img"
                shutil.copyfile(final, named)
                subprocess.run([*command, "verify_image", "--image", str(named), "--key", str(key)], check=True)
        save_json(record, {"path": str(final), "sha256": digest})
    return final, digest


def confirm(phrase):
    require(input(f"Type {phrase} to continue\n> ") == phrase, "Operation canceled.")


def check_plan(device, work, folder):
    device.identify()
    require(device.snapshot() == gpt_files(work / folder), "The phone's GPT differs from the saved working copy.")


def load_layout(work):
    proposal = work / "gpt-propuesto"
    expected, table, primary, backup = gpt.prepare(work / "gpt-original")
    require(read_json(proposal / "layout.json") == expected and gpt_files(proposal) == {
        "backup-table": table, "primary-table": table, "primary-header": primary, "backup-header": backup,
    }, "The proposed GPT has changed since it was created.")
    return expected


def change_gpt(device, work, restore=False, *, confirmed=False, avb=None):
    original = work / "gpt-original"
    proposal = work / "gpt-propuesto"
    layout, inputs, _ = prepared(work)
    require(not (work / "formato-iniciado").exists(),
            "Formatting has started. Restoring the GPT alone can no longer recover Android data.")
    start, target = (proposal, original) if restore else (original, proposal)
    check_plan(device, work, start.name)
    if not restore:
        require(device.shell("command -v twrp") != "", "Recovery must provide the twrp command-line tool.")
        boot_node = device.node("boot_b")
        require(int(device.shell(f"blockdev --getsize64 {boot_node}")) == BOOT_BYTES
                and device.range_sha(boot_node, 0, BOOT_BYTES) == inputs["stock_b_sha"],
                "The current boot_b must match the original ROM backup.")
        select_boot(work, device, avb=avb)
        if not confirmed:
            print("This change halves Android storage. The clean install erases your Android data.")
            print("Back up your Android data and keep an independent route to Recovery.")
    if not confirmed:
        confirm("RESTORE GPT" if restore else "APPLY GPT AND WIPE ANDROID")
    device.unmount_data()

    def write_copy(folder, name):
        path = folder / (name + ".bin")
        digest, size = measure(path)
        device.write(path, device.disk, layout[name.replace("-", "_") + "_lba"] * BLOCK, size, digest)

    try:
        for name in GPT_ORDER:
            write_copy(target, name)
        require(device.snapshot() == gpt_files(target), "GPT verification failed.")
    except (Exception, KeyboardInterrupt):
        print("The write failed. Attempting to restore both previous GPT copies.", file=sys.stderr)
        try:
            for name in GPT_ORDER:
                write_copy(start, name)
            require(device.snapshot() == gpt_files(start), "GPT restoration requires inspection.")
        except Exception as error:
            raise RuntimeError(f"GPT state is uncertain. Keep your backups and leave the device in Recovery: {error}") from error
        raise
    print("Both GPT copies verified. Restarting Recovery to reload the disk layout.")
    try:
        device.run("reboot", "recovery")
    except subprocess.SubprocessError:
        if not confirmed:
            raise
        print("Recovery disconnected during the reboot request. Waiting for the new layout.", flush=True)


def target_nodes(device, work, layout):
    check_plan(device, work, "gpt-propuesto")
    result = {}
    for key in ("android", "ios"):
        part = layout[key]
        node = device.node(part["name"])
        start = int(device.shell(f"cat /sys/class/block/{Path(node).name}/start")) * 512
        size = int(device.shell(f"blockdev --getsize64 {node}"))
        require(node.rstrip("0123456789") == device.disk and start == part["first_lba"] * BLOCK
                and size == part["bytes"], "Recovery still sees the old boundaries. Restart Recovery.")
        result[key] = node
    return result


def wait_for_recovery_layout(device, work, timeout=120):
    print("Waiting for the same POCO to return to OrangeFox with the new layout...", flush=True)
    layout = load_layout(work)
    deadline = time.monotonic() + timeout
    last_error = None
    while time.monotonic() < deadline:
        try:
            target_nodes(device, work, layout)
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            last_error = error
            time.sleep(2)
        else:
            print("OrangeFox is back and the new partition boundaries are verified.", flush=True)
            return
    raise ValueError("OrangeFox did not come back with the new layout. Open it and rerun the installer "
                     f"with the same work folder to resume. Last check: {last_error}") from last_error


def check_f2fs(device, node, capacity):
    blob = device.read(node, 0, 2 * BLOCK)
    for start in (1024, 5120):
        magic = struct.unpack_from("<I", blob, start)[0]
        shift = struct.unpack_from("<I", blob, start + 16)[0]
        blocks = struct.unpack_from("<Q", blob, start + 36)[0]
        require(magic == 0xf2f52010 and shift == 12 and 0 < blocks << shift <= capacity,
                "F2FS exceeds the new partition boundary or formatting failed.")


def check_recovery_format(device):
    fstab = device.shell("cat /etc/recovery.fstab")
    require("hakios16" not in fstab and any(
        line.split()[:3] == ["/dev/block/by-name/userdata", "/data", "f2fs"]
        for line in fstab.splitlines()
    ), "Recovery's fstab does not declare the expected userdata format.")


def format_android(device, work, *, confirmed=False):
    layout, _, _ = prepared(work)
    nodes = target_nodes(device, work, layout)
    require(not (work / "android-formateado").exists(), "Android has already been formatted in this session.")
    check_recovery_format(device)
    if not confirmed:
        confirm("FORMAT ANDROID")
    device.unmount_data()
    (work / "formato-iniciado").touch()
    print(device.shell("twrp format data", timeout=1200))
    target_nodes(device, work, layout)
    check_f2fs(device, nodes["android"], layout["android"]["bytes"])
    (work / "android-formateado").touch()
    print("Both F2FS superblocks fit in the Android partition.")


def install_ios(device, work, *, confirmed=False):
    layout, _, rows = prepared(work)
    nodes = target_nodes(device, work, layout)
    require((work / "android-formateado").is_file(), "Format and verify the Android partition first.")
    check_f2fs(device, nodes["android"], layout["android"]["bytes"])
    device.check_unmounted(nodes["ios"])
    for path, _, size, digest in rows:
        require(measure(path, size)[0] == digest, f"Input image has changed: {path.name}")
    if not confirmed:
        confirm("RESTORE IOS 16")
    clean_data = work / "firmware" / "data.hfs"
    compress_data = rows[2][0] == clean_data and device.supports_gzip()
    for path, offset, size, digest in rows:
        device.write(path, nodes["ios"], offset, size, digest, compressed=compress_data and path == clean_data)
    check_plan(device, work, "gpt-propuesto")
    (work / "ios-verificado").touch()
    print("iOS 16 passed readback verification. The next step installs the selector.")


def install_selector(device, work, *, confirmed=False, avb=None):
    layout, inputs, rows = prepared(work)
    nodes = target_nodes(device, work, layout)
    require((work / "ios-verificado").is_file(), "Restore and verify iOS first.")
    for _, offset, size, digest in (rows[0], rows[1], rows[3]):
        require(device.range_sha(nodes["ios"], offset, size) == digest, "The iOS partition contents have changed.")
    final, digest = select_boot(work, device, avb=avb)
    node = device.node("boot_b")
    current = device.range_sha(node, 0, BOOT_BYTES)
    backup = work / "boot_b-original.img"
    if current == digest:
        print("The selector is already installed and verified.")
        return
    require(current == inputs["stock_b_sha"], "The phone's boot_b differs from the original input image.")
    if not backup.exists():
        temp = backup.with_suffix(".part")
        with temp.open("wb") as out:
            subprocess.run([*device.adb, "exec-out", f"dd if={node} bs=4M count=16"],
                           stdout=out, check=True, timeout=120)
        require(measure(temp, BOOT_BYTES)[0] == current, "Could not save a verified boot_b backup.")
        temp.replace(backup)
    require(measure(backup, BOOT_BYTES)[0] == current, "The boot_b backup does not match.")
    if not confirmed:
        confirm("INSTALL BOOT_B")
    try:
        device.write(final, node, 0, BOOT_BYTES, digest)
    except (Exception, KeyboardInterrupt):
        device.write(backup, node, 0, BOOT_BYTES, current)
        print("The original boot_b was restored and verified.")
        raise
    print("boot_b verified. Select slot B in the bootloader and reboot.")


def build_ios18(work):
    lane = ROOT / "ios18"
    image_dir = work / "ios18-imagenes"
    image_dir.mkdir(exist_ok=True)
    downloaded = optional_image("Drop ipocos-ios18-loader.img here, or press Enter to build from source.")
    kernel = ask_path("Drop the iOS 18 XNU kernel built for duchamp (Mach-O).")
    md0 = ask_path("Drop md0.apfs from the iOS 18 port.")
    md1 = ask_path("Drop the iOS 18 Redwood overlay (md1 APFS).")
    android = ask_path("Drop the uncompressed ARM64 Image from the compatible Recovery.")
    system_map = ask_path("Drop the iOS 18 System XTBL generated for your phone.")
    data_map = ask_path("Drop the iOS 18 Data XTBL generated for your phone.")
    for path in (kernel, md0, md1, android, system_map, data_map):
        require(path.is_file(), f"Missing file: {path.name}")
    loader = image_dir / "loader-ios18.bin"
    output = image_dir / "boot-ios18-experimental.img"
    require(not output.exists(), "This session already contains an iOS 18 image.")
    if downloaded is None:
        subprocess.run(["sh", str(lane / "build-loader.sh"), str(loader)], check=True)
    else:
        loader = downloaded[0]
    with loader.open("rb") as raw_loader:
        raw_loader.seek(56)
        require(raw_loader.read(4) == b"ARMd", "The iOS 18 loader must be a raw ARM64 Image.")
    env = {**os.environ, "HAKIOS_KERNEL": str(kernel), "HAKIOS_LOADER": str(loader)}
    subprocess.run([sys.executable, str(lane / "tools/package-full18-boot.py"),
                    str(output), str(md0), str(md1), str(android), str(system_map), str(data_map)],
                   env=env, check=True)
    _, content, _ = boot_content(output)
    decoded = subprocess.check_output([os.environ.get("LZ4", "lz4"), "-dc"], input=content)
    md1_offset = 0x1400000 + ((md0.stat().st_size + 0x3fff) & ~0x3fff)
    data_magic, data_size, data_offset = struct.unpack_from("<4sIQ", decoded, 0xffff0)
    require(data_magic == b"VTBL" and data_size == data_map.stat().st_size, "Invalid Data extent table.")
    for path, offset in ((kernel, 0x100000), (md0, 0x1400000), (md1, md1_offset),
                         (system_map, 0x60000), (data_map, data_offset)):
        require(decoded[offset:offset + path.stat().st_size] == path.read_bytes(),
                f"The candidate is missing {path.name}.")
    print(f"Experimental iOS 18 image: {output}")
    print("Packaging is complete. See the iOS 18 guide for the hardware test layout.")


def audit_android(_work):
    package = ask_path("Drop the Android ROM ZIP.")
    slot = input("Active slot before applying the OTA (a/b)\n> ").strip().lower()
    require(slot in ("a", "b"), "Enter slot a or b.")
    subprocess.run([sys.executable, str(SELECTOR / "audit-rom.py"), str(package),
                    "--device", "duchamp", "--current-slot", slot], check=True)


@contextmanager
def installer_lock(work):
    work.mkdir(parents=True, exist_ok=True)
    with (work / ".installer.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as error:
            raise ValueError("An installer is already using this work folder.") from error
        yield


def main():
    print("iPocOS · POCO X6 Pro · Android + iOS 16.7.16 · clean install")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", type=Path, help="Local working directory for this installation.")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--guided", action="store_true", help="Prepare an iPhone X IPSW and open the guided installer.")
    mode.add_argument("--repair-slot-b", action="store_true", help="Repair AVB on an already installed unsigned slot B selector.")
    parser.add_argument("--unsigned-slot-b", action="store_true",
                        help="Guided install with verification disabled on slot B by explicit choice.")
    mode.add_argument("--prepare", type=Path, metavar="IPSW", help="Build the iOS volumes on macOS or Linux without a phone.")
    config = parser.parse_args()
    if config.unsigned_slot_b and not config.guided:
        parser.error("--unsigned-slot-b requires the guided installer.")
    if config.repair_slot_b:
        work = (config.work or Path.home() / "ipocos-work").resolve()
        with installer_lock(work):
            repair_slot_b(work)
        return
    if config.prepare:
        work = (config.work or Path.home() / "ipocos-work").resolve()
        ipsw_build.build_firmware(config.prepare, work / "firmware")
        print(f"System and clean Data are ready in {work}. Open the guided installer to continue.")
        return
    if config.guided and config.work is None:
        entered = input("Press Enter to use ~/ipocos-work, or drag a different work folder here.\n> ").strip()
        config.work = input_path(entered) if entered else Path.home() / "ipocos-work"
    work = (config.work or ask_path("Drop or enter the path to a working directory on this computer.")).resolve()
    if config.guided:
        with installer_lock(work):
            if not (work / "firmware" / "selector.img").is_file():
                value = input("Press Enter to download iOS 16.7.16 from Apple, or drag in the IPSW you already have.\n> ").strip()
                ipsw = input_path(value).resolve() if value else None
                ipsw_build.build_firmware(ipsw, work / "firmware")
            print("iOS files are ready. Connect the POCO in OrangeFox when you want to install.")
            if input("Press Enter to finish here, or type INSTALL to continue on the phone.\n> ").strip() == "INSTALL":
                guided_install(work, unsigned_slot_b=config.unsigned_slot_b)
        return
    work.mkdir(parents=True, exist_ok=True)
    device = None
    actions = {
        "1": ("Read the GPT in Recovery and plan the 50/50 layout", snapshot_and_plan),
        "2": ("Prepare iOS 16 images and build the selector locally", build_images),
        "3": ("Apply and verify the GPT, then reboot Recovery", change_gpt),
        "4": ("Format and verify the Android partition", format_android),
        "5": ("Restore and verify iOS 16", install_ios),
        "6": ("Back up boot_b and install the selector", install_selector),
        "7": ("Restore the original GPT before formatting", lambda d, w: change_gpt(d, w, restore=True)),
        "8": ("Audit an Android ROM ZIP offline", audit_android),
        "9": ("Package an experimental iOS 18 image", build_ios18),
    }
    while True:
        print()
        for index, (name, _) in actions.items():
            print(f"{index}. {name}")
        choice = input("0. Exit\n> ").strip()
        if choice == "0":
            return
        if choice not in actions:
            continue
        try:
            if choice in {"2", "8", "9"}:
                actions[choice][1](work)
                continue
            if device is None:
                subprocess.run([os.environ.get("ADB", "adb"), "devices", "-l"], check=True)
                serial = input("POCO ADB serial in Recovery\n> ").strip()
                require(re.fullmatch(r"[A-Za-z0-9_.:-]+", serial), "Invalid ADB serial.")
                device = Recovery(serial)
            actions[choice][1](device, work)
        except (OSError, ValueError, KeyError, AssertionError, RuntimeError, subprocess.SubprocessError) as error:
            print(f"Step stopped. {error}", file=sys.stderr)


if __name__ == "__main__":
    try:
        main()
    except (KeyboardInterrupt, EOFError):
        sys.exit(1)
    except (OSError, ValueError, KeyError, AssertionError, RuntimeError, subprocess.SubprocessError,
            zipfile.BadZipFile, plistlib.InvalidFileException) as error:
        sys.exit(f"iPocOS stopped. {error}")
