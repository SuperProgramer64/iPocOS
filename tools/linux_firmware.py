"""Read the Apple firmware's APFS volumes on Linux without using a host disk."""
import os
from contextlib import contextmanager
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

APFS_REPOSITORY = "https://github.com/sgan81/apfs-fuse.git"
APFS_REVISION = "66b86bd525e8cb90f9012543be89b1f092b75cf3"


def find_reader(work):
    fuse = Path("/dev/fuse")
    if not os.access(fuse, os.R_OK | os.W_OK):
        raise ValueError("Linux needs an accessible /dev/fuse to open the Apple firmware.")
    for program, package in (("fusermount3", "fuse3"), ("mkfs.hfsplus", "hfsprogs")):
        if not shutil.which(program):
            raise ValueError(f"Install the Linux {package} package, then run ./install.sh again.")
    override = os.environ.get("IPOCOS_APFS_FUSE")
    if override:
        executable = shutil.which(os.path.expanduser(override))
        if not executable:
            raise ValueError("IPOCOS_APFS_FUSE must point to an executable apfs-fuse with LZBITMAP support.")
        return executable
    cache = work / "tools"
    installed = cache / f"apfs-fuse-{APFS_REVISION}"
    if installed.is_file() and os.access(installed, os.X_OK):
        return str(installed)
    if not all(shutil.which(program) for program in ("git", "cmake", "c++", "make")):
        raise ValueError("Install git, cmake and build-essential on Linux, then run ./install.sh again.")
    cache.mkdir(exist_ok=True)
    print("Building the APFS reader for Linux. The installer does this once.", flush=True)
    with tempfile.TemporaryDirectory(prefix="apfs-fuse-", dir=cache) as temp:
        source = Path(temp) / "source"
        build = Path(temp) / "build"
        git = ["git", "-C", str(source)]
        subprocess.run(["git", "init", "-q", str(source)], check=True)
        subprocess.run([*git, "fetch", "-q", "--depth=1", APFS_REPOSITORY, APFS_REVISION], check=True)
        subprocess.run([*git, "checkout", "-q", "--detach", APFS_REVISION], check=True)
        subprocess.run([*git, "submodule", "update", "--init", "--depth=1"], check=True)
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-DUSE_FUSE3=ON",
                        "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"], check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "apfs-fuse",
                        "--parallel", str(min(4, os.cpu_count() or 1))], check=True)
        (build / "apfs-fuse").replace(installed)
    return str(installed)


def volume_root(mount):
    # Apple restore containers store the filesystem and a separate private directory.
    # macOS and 7-Zip expose the filesystem root directly. apfs-fuse exposes both.
    if not (mount / "System").exists() and (mount / "private-dir").is_dir():
        tree = mount / "root"
        if not tree.is_symlink() and (tree / "System/Library").is_dir():
            return tree
    return mount


@contextmanager
def mounted(image, directory, reader):
    directory.mkdir()
    with tempfile.TemporaryFile() as log:
        process = subprocess.Popen([reader, "-o", "ro", str(image), str(directory)],
                                   stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 90
            while not directory.is_mount():
                if process.poll() not in (None, 0) or time.monotonic() >= deadline:
                    log.seek(0, os.SEEK_END)
                    log.seek(max(0, log.tell() - 2048))
                    detail = log.read().decode("utf-8", "replace").strip()
                    raise ValueError(f"Linux could not mount Apple firmware volume {image.name}. {detail}")
                time.sleep(0.1)
            yield volume_root(directory)
        finally:
            if directory.is_mount():
                subprocess.run(["fusermount3", "-u", str(directory)], check=True, timeout=30)
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
