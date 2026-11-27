"""Build iPocOS 16 on macOS or Linux from a retail iPhone X restore image."""
from contextlib import ExitStack, contextmanager
import hashlib
import importlib.util
import json
import lzma
import os
from pathlib import Path
import plistlib
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

from tools import linux_firmware

ROOT = Path(__file__).resolve().parents[1]
KIT = ROOT / "ios16" / "installer"
GIB = 1 << 30
BUILD_SPACE = 20 * GIB
BLOCK = 4096


def components(archive):
    info = archive.getinfo("BuildManifest.plist")
    if info.file_size > 16 << 20:
        raise ValueError("Unexpected firmware manifest size.")
    manifest = plistlib.loads(archive.read(info))
    if (manifest.get("ProductVersion"), manifest.get("ProductBuildVersion")) != ("16.7.16", "20H392") or not (
            {"iPhone10,3", "iPhone10,6"} & set(manifest.get("SupportedProductTypes", []))):
        raise ValueError("Choose the original iPhone X iOS 16.7.16 (20H392) restore IPSW.")
    for identity in manifest["BuildIdentities"]:
        if identity["Info"].get("DeviceClass") == "d22ap" and identity["Info"].get("RestoreBehavior") == "Erase":
            names = [identity["Manifest"][key]["Info"]["Path"] for key in ("OS", "Cryptex1,SystemOS", "Cryptex1,AppOS")]
            if len(set(names)) == 3 and all(Path(n).name == n and n.endswith(".dmg") and
                                            0 < archive.getinfo(n).file_size <= 8 * GIB for n in names):
                return names
    raise ValueError("The IPSW is missing the iPhone X restore volumes.")


def run(*args):
    return subprocess.check_output([str(arg) for arg in args])


@contextmanager
def mounted_macos(image, directory):
    directory.mkdir()
    device = None
    with image.open("rb") as stream:
        stream.seek(32)
        raw = stream.read(4) == b"NXSB"
    options = ["-imagekey", "diskimage-class=CRawDiskImage"] if raw else []
    try:
        result = plistlib.loads(run("hdiutil", "attach", "-plist", "-readonly", "-nobrowse", "-owners", "on",
                                    "-mountpoint", directory, *options, image))
        devices = result["system-entities"]
        device = next(e["dev-entry"] for e in devices if "dev-entry" in e)
        if not any(e.get("mount-point") == str(directory) for e in devices):
            raise ValueError(f"Could not mount firmware volume {image.name}.")
        yield directory
    finally:
        if device:
            run("hdiutil", "detach", device)


def make_data(destination, size=128 * GIB):
    # One sector is reserved for the installer marker, outside the HFS+ filesystem.
    with destination.open("xb") as out:
        out.truncate(size - BLOCK)
    options = ["-J", "-s", "-b", str(BLOCK), "-v", "Data"]
    if sys.platform == "linux":
        run("mkfs.hfsplus", *options, destination)
    else:
        info = plistlib.loads(run("hdiutil", "attach", "-plist", "-nomount", "-imagekey",
                                  "diskimage-class=CRawDiskImage", destination))
        device = info["system-entities"][0]["dev-entry"]
        try:
            run("newfs_hfs", *options, device.replace("/dev/disk", "/dev/rdisk"))
        finally:
            run("hdiutil", "detach", device)
    with destination.open("r+b") as out:
        out.seek(1024)
        header = out.read(512)
        block_size, blocks = struct.unpack_from(">II", header, 40)
        flags, = struct.unpack_from(">I", header, 4)
        if (header[:2] != b"HX" or not flags & (1 << 13)
                or block_size != BLOCK or blocks * block_size != size - BLOCK):
            raise ValueError("The new Data image is not the expected journaled HFS+ volume.")
        out.truncate(size)


def assemble_payload(core, overlay, android, system_header, system_bytes):
    def align(n, unit):
        return (n + unit - 1) // unit * unit
    def extent(size, checksum=0):
        return struct.pack("<4sIQQQQII", b"XTBL", 1, size, 0, 0, size, checksum, 0)
    if len(core) != 0x1400000 or core[56:60] != b"ARMd" or core[0x100000:0x100004] != bytes.fromhex("cffaedfe"):
        raise ValueError("Invalid Duchamp loader or XNU kernel.")
    if overlay[32:36] != b"NXSB" or system_header[32:36] != b"NXSB" or android[56:60] != b"ARMd":
        raise ValueError("Invalid boot input.")
    md1 = 0x1404000
    var = align(md1 + len(overlay), 0x4000)
    fallback = align(var + 48, 2 << 20)
    end = align(fallback + len(android), BLOCK)
    if end >= 0x7000000:
        raise ValueError("The combined payload exceeds the loader's memory range.")
    payload = bytearray(end)
    payload[:len(core)] = core
    struct.pack_into("<Q", payload, 16, align(end, 2 << 20))
    struct.pack_into("<QQQ", payload, 32, len(android) << 32 | fallback, 0x4000, len(overlay))
    payload[0xe0000:0xe0030] = extent(system_bytes, zlib.crc32(system_header))
    struct.pack_into("<4sIQ", payload, 0xffff0, b"VTBL", 48, var)
    payload[md1:md1 + len(overlay)] = overlay
    payload[var:var + 48] = extent(128 * GIB)
    payload[fallback:fallback + len(android)] = android
    return payload


def load_writer():
    spec = importlib.util.spec_from_file_location("mkapfs", KIT / "mkapfs.py")
    writer = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(writer)
    return writer


def system_tree(writer, path, name="", top=False, exclude=None):
    # Never follow a firmware symlink into the host filesystem.
    meta = path.lstat()
    if stat.S_ISDIR(meta.st_mode):
        node = writer.Node(name, meta.st_mode)
        for child in path.iterdir():
            if (top and child.name.startswith(".")) or child == exclude:
                continue
            item = system_tree(writer, child, child.name, exclude=exclude)
            if item:
                node.children[item.name] = item
    elif stat.S_ISREG(meta.st_mode):
        node = writer.Node(name, meta.st_mode, source=str(path))
    elif stat.S_ISLNK(meta.st_mode):
        node = writer.Node(name, meta.st_mode, target=os.fsencode(os.readlink(path)))
    else:
        return None
    node.uid, node.gid = meta.st_uid, meta.st_gid
    return node


def directory(writer, root, path):
    for name in path.split("/") if path else ():
        child = root.children.get(name)
        if child is None:
            child = root.children[name] = writer.Node(name, stat.S_IFDIR | 0o755)
        if not stat.S_ISDIR(child.mode):
            raise ValueError(f"Unexpected symlink or file in firmware directory {path}.")
        root = child
    return root


def write_volume(writer, name, root, target):
    # Uncompressed regular files are read straight from the read-only Apple mounts.
    # This profile's UFS root is disk-backed. It does not put System into phone RAM.
    vol = writer.Volume(0, name, root, False, 1683900000000000000)
    image = writer.Container([vol], 256, target.name)
    image.layout()
    if target.exists() or shutil.disk_usage(target.parent).free < image.block_count * BLOCK + (128 << 20):
        raise ValueError(f"Choose a work folder with room for {image.block_count * BLOCK / GIB:.1f} GiB for {name}.")
    image.write(str(target))
    with target.open("rb") as stream:
        header = stream.read(BLOCK)
    if header[32:36] != b"NXSB" or struct.unpack_from("<Q", header, 40)[0] * BLOCK != target.stat().st_size:
        raise ValueError(f"{name} APFS verification failed.")


def preserve_firmware_files(root, volumes, temp):
    # Some stock Apple files are root-only when the DMG is mounted with owners on.
    # Read their bytes from the same local image and preserve the mounted metadata.
    for child in root.children.values():
        preserve_firmware_files(child, volumes, temp)
    if root.source is None or os.access(root.source, os.R_OK):
        return
    source = Path(root.source)
    extractor = shutil.which("7zz") or shutil.which("7z")
    if not extractor:
        raise ValueError("Install 7-Zip (sevenzip on macOS, 7zip on Ubuntu), then reopen the installer.")
    for mount, image in volumes:
        if source.is_relative_to(mount):
            name = source.relative_to(mount).as_posix()
            fd, destination = tempfile.mkstemp(prefix="firmware-file-", dir=temp)
            with os.fdopen(fd, "wb") as stream:
                subprocess.run([extractor, "x", "-so", "-spd", str(image), name], check=True, stdout=stream)
            if Path(destination).stat().st_size != source.stat().st_size:
                raise ValueError(f"Could not read stock firmware file {name}.")
            root.source = destination
            return
    raise ValueError(f"Could not read required file {source.name}.")


def build_volumes(volumes, output, temp):
    writer = load_writer()
    apple, os_cryptex, app_cryptex = (mount for mount, _ in volumes)
    print("Reading the Apple System and Cryptex files. This may take several minutes.", flush=True)
    system = system_tree(writer, apple, top=True, exclude=apple / "private/var")
    library = directory(writer, system, "System/Library")
    jobs = library.children["LaunchDaemons"]
    binaries = directory(writer, system, "sbin").children
    binaries["launchd.darwin"] = binaries.pop("launchd")
    binaries["launchd.darwin"].name = "launchd.darwin"
    overlay = temp / "redwood"
    overlay.mkdir()
    with zipfile.ZipFile(KIT / "hardware.zip") as kit:
        for entry in kit.infolist():
            path = overlay / entry.filename
            if not path.resolve().is_relative_to(overlay):
                raise ValueError("Invalid path in the iPocOS hardware kit.")
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(kit.read(entry))
            path.chmod(0o755 if entry.filename.split("/")[0] in {"bin", "sbin", "lib"} else 0o644)
    (overlay / "q.metallib").symlink_to("/System/Library/Frameworks/QuartzCore.framework/default.metallib")
    stage0 = overlay / "stage0"
    new_stage0 = temp / "stage0"
    stage0.rename(new_stage0)
    binaries["launchd"] = writer.Node("launchd", stat.S_IFREG | 0o755, source=str(new_stage0))
    library.children["LaunchDaemons"] = writer.Node("LaunchDaemons", stat.S_IFLNK | 0o777, target=b"/redwood/LaunchDaemons")
    library.children.pop("NanoLaunchDaemons", None)
    library.children.pop("LaunchAngels", None)
    if "xpc" in library.children:
        library.children["xpc"].children.pop("launchd.plist", None)
    for path in ("redwood", "dev", "System/Volumes/Darwin"):
        directory(writer, system, path)
    private = directory(writer, system, "private")
    private.children.pop("var", None)
    staged_apps = apple / "private/var/staged_system_apps"
    if staged_apps.is_dir():
        staged = system_tree(writer, staged_apps)
        directory(writer, system, "Applications").children.update(staged.children)
    directory(writer, system, "private/var")
    cryptex = directory(writer, system, "System/Cryptexes")
    cryptex.children["OS"] = system_tree(writer, os_cryptex, "OS", True)
    cryptex.children["App"] = system_tree(writer, app_cryptex, "App", True)
    cache = directory(writer, cryptex.children["OS"], "System/Library/Caches/com.apple.dyld")
    for name in list(cache.children):
        if name.endswith(".symbols"):
            del cache.children[name]
    if "dyld_shared_cache_arm64" not in cache.children or not any(n.endswith(".dyldlinkedit") for n in cache.children):
        raise ValueError("The OS cryptex is missing its dyld shared cache.")
    for subdir, name, target in (("System/Library/Extensions", "HakiosMetal.bundle", "/redwood/lib/HakiosMetal.bundle"),
                                 ("System/Library/Audio/Plug-Ins/HAL", "HakiosAudio.driver", "/redwood/lib/HakiosAudio.driver")):
        directory(writer, system, subdir).children[name] = writer.Node(name, stat.S_IFLNK | 0o777, target=target.encode())
    stock_jobs = set((KIT / "jobs.txt").read_text().splitlines())
    for name in sorted(stock_jobs & jobs.children.keys()):
        source = jobs.children[name]
        if not source.source:
            continue
        preserve_firmware_files(source, volumes, temp)
        job = plistlib.loads(Path(source.source).read_bytes())
        job["StandardErrorPath"] = "/dev/console"
        job.pop("_LimitLoadToDeviceTree", None)
        if name == "com.apple.bluetoothd.plist":
            args = job.get("ProgramArguments", [])
            job.setdefault("EnvironmentVariables", {})["BT_HCI_TRANSPORT"] = "H4:POSIX:com.apple.uart.bluetooth,115200"
            job["ThrottleInterval"] = 15
            job["Program"] = "/redwood/bin/btlaunch"
            job["ProgramArguments"] = [job["Program"], *args]
        if name == "com.apple.BlueTool.plist":
            job["ProgramArguments"] = ["/redwood/bin/btfirmware"]
        if isinstance(job.get("ThrottleInterval"), str) and job["ThrottleInterval"].isdigit():
            job["ThrottleInterval"] = int(job["ThrottleInterval"])
        (overlay / "LaunchDaemons" / name).write_bytes(plistlib.dumps(job, fmt=plistlib.FMT_BINARY))
    if not (overlay / "LaunchDaemons/com.apple.SpringBoard.plist").is_file():
        raise ValueError("SpringBoard was missing from the firmware launch jobs.")
    subprocess.run([sys.executable, str(KIT / "mkapfs.py"), "-z", "--plain", "fw", "-o",
                    str(output / "redwood.apfs"), "redwood=redwood"], cwd=temp, check=True)
    preserve_firmware_files(system, volumes, temp)
    print("Writing the System volume. This can take a while on an external drive.", flush=True)
    write_volume(writer, "System", system, output / "system.apfs")


def verify_ipsw(ipsw, profile):
    if ipsw.stat().st_size != profile["size"]:
        raise ValueError("The original IPSW has an unexpected size.")
    print("Verifying the original Apple firmware (SHA-256)...", flush=True)
    digest = hashlib.sha256()
    with ipsw.open("rb") as stream:
        while chunk := stream.read(8 << 20):
            digest.update(chunk)
    if digest.hexdigest() != profile["sha256"]:
        raise ValueError("The IPSW checksum differs from the matching Apple restore image.")


def require_space(directory, needed):
    if shutil.disk_usage(directory).free < needed:
        raise ValueError(f"Choose a work folder with at least {(needed + GIB - 1) // GIB} GiB free.")


def download_ipsw(profile, directory, *, reserve=0):
    directory.mkdir(parents=True, exist_ok=True)
    name = profile["url"].rsplit("/", 1)[-1]
    ipsw = directory / name
    partial = ipsw.with_suffix(".ipsw.part")
    if ipsw.exists():
        require_space(directory, reserve)
        verify_ipsw(ipsw, profile)
        return ipsw
    have = partial.stat().st_size if partial.exists() else 0
    require_space(directory, reserve + max(0, profile["size"] - have))
    if have < profile["size"]:
        print("Downloading the original iPhone X iOS 16.7.16 IPSW from Apple...", flush=True)
        subprocess.run(["curl", "--fail", "--location", "--proto", "=https", "--proto-redir", "=https",
                        "--retry", "2", "--continue-at", "-", "--progress-bar", "--output", str(partial),
                        profile["url"]], check=True)
    try:
        verify_ipsw(partial, profile)
    except ValueError:
        partial.unlink()
        raise
    partial.replace(ipsw)
    return ipsw


def build_firmware(ipsw, work):
    if sys.platform not in {"darwin", "linux"}:
        raise ValueError("IPSW preparation requires macOS or Linux.")
    if work.exists():
        raise ValueError(f"Choose a new work folder or use the prepared files in {work}.")
    if not (shutil.which("7zz") or shutil.which("7z")):
        raise ValueError("Install 7-Zip (sevenzip on macOS, 7zip on Ubuntu), then reopen the installer.")
    profile = json.loads((ROOT / "ios16/firmware.json").read_text())
    work.parent.mkdir(parents=True, exist_ok=True)
    reader = linux_firmware.find_reader(work.parent) if sys.platform == "linux" else None
    if ipsw is None:
        ipsw = download_ipsw(profile, work.parent / "downloads", reserve=BUILD_SPACE)
    else:
        if ipsw.stat().st_size != profile["size"]:
            raise ValueError("Choose the original iPhone X iOS 16.7.16 (20H392) restore IPSW.")
        require_space(work.parent, BUILD_SPACE)
        verify_ipsw(ipsw, profile)
    with zipfile.ZipFile(ipsw) as archive, tempfile.TemporaryDirectory(prefix=".ipocos-", dir=work.parent) as staging:
        names = components(archive)
        staging = Path(staging)
        output = staging / "ready"
        output.mkdir()
        with ExitStack() as mounts:
            volumes = []
            for index, name in enumerate(names):
                print(f"Opening Apple firmware volume {index + 1} of 3...", flush=True)
                image = staging / name
                with archive.open(name) as src, image.open("xb") as dst:
                    shutil.copyfileobj(src, dst, 4 << 20)
                mountpoint = staging / f"volume{index}"
                mount = linux_firmware.mounted(image, mountpoint, reader) if reader else mounted_macos(image, mountpoint)
                volumes.append((mounts.enter_context(mount), image))
            build_volumes(volumes, output, staging)
        print("Formatting a new, empty iOS Data volume...", flush=True)
        make_data(output / "data.hfs")
        (output / "selector.img").write_bytes(lzma.decompress((KIT / "selector.xz").read_bytes()))
        output.rename(work)
    return work
