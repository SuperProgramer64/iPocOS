#!/usr/bin/env python3
"""The two small RAM disks of the user-space test: no Darwin, only the project's own programs.

  mkminiroot.py [OUTDIR]       default: duchamp-loader/miniroot

  md0.apfs   the root (rd=md0): stage0 as /sbin/launchd, and the mount points it and init use
  md1.apfs   mounted by stage0 on /redwood: the real init and what its checks read. Its etc/rc does
             not hand over to Darwin's launchd, which is not here: init runs its checks and halts.

The system image (userland/system.apfs, 2.5 GB) needs the UFS driver and more RAM; this does not.
What the kernel's own apfs reads is made by the project's mkapfs.py, the way userland/build.sh does it.
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
HAKIOS = Path(os.environ.get('HAKIOS_TREE', '/path/to/hakios-build-tools'))
USERLAND = Path(os.environ.get('HAKIOS_USERLAND', HAKIOS / 'userland'))
MKAPFS = HAKIOS / 'tools/apfs/mkapfs.py'

RC = """# duchamp: user-space test without Darwin. init has run its checks; nothing to hand over to.
"""


def install(source, target, mode=0o755):
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)
    target.chmod(mode)


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / 'miniroot'
    out.mkdir(parents=True, exist_ok=True)
    md0, md1 = out / 'md0', out / 'md1'
    for tree in (md0, md1):
        shutil.rmtree(tree, ignore_errors=True)

    install(USERLAND / 'obj/stage0', md0 / 'sbin/launchd')
    for directory in ('redwood', 'dev', 'private/var'):
        (md0 / directory).mkdir(parents=True)
    (md0 / 'var').symlink_to('private/var')

    install(USERLAND / 'obj/init', md1 / 'sbin/init')
    install(USERLAND / 'root/bin/child', md1 / 'bin/child')
    install(USERLAND / 'root/etc/var.skel', md1 / 'etc/var.skel', 0o644)
    install(USERLAND / 'root/etc/motd', md1 / 'etc/motd', 0o644)
    install(USERLAND / 'root/share/pattern.bin', md1 / 'share/pattern.bin', 0o644)
    (md1 / 'etc/rc').write_text(RC)

    for name, volume, tree in (('md0.apfs', 'Boot', md0), ('md1.apfs', 'redwood', md1)):
        subprocess.run([sys.executable, str(MKAPFS), '-z', '-o', str(out / name), f'{volume}={tree}'],
                       check=True, capture_output=True)
        print(f'{out / name}: {(out / name).stat().st_size} bytes')


if __name__ == '__main__':
    main()
