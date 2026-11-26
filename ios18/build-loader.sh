#!/bin/sh
set -eu
here=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
output=${1:?usage: build-loader.sh OUTPUT}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
args=$(sed "s/epoch=[0-9][0-9]*/epoch=$(date +%s)/" "$here/boot-args.txt")
for src in start.S duchamp_xnu.c; do
    "${CLANG:-clang}" --target=aarch64-linux-gnu -ffreestanding -nostdlib \
      -fno-builtin -fno-stack-protector -fno-pic -fno-pie -mgeneral-regs-only \
      -mstrict-align -Os -DXNU_UFS_BRINGUP=1 -DXNU_CORES=7 -DLOADER_WATCH=1 \
      -DXNU_FULL_SCREEN=1 -DXNU_RUN_LIMIT_S=0u -DXNU_UFS_ROOT=1 \
      "-DXNU_BOOT_ARGS=\"$args\"" -c "$here/loader/$src" -o "$work/$src.o"
done
if [ -n "${ZIG:-}" ]; then
    "$ZIG" ld.lld -T "$here/loader/link.ld" --build-id=none --oformat binary \
        "$work/start.S.o" "$work/duchamp_xnu.c.o" -o "$output"
else
    "${LD_LLD:-ld.lld}" -T "$here/loader/link.ld" --build-id=none --oformat binary \
        "$work/start.S.o" "$work/duchamp_xnu.c.o" -o "$output"
fi
