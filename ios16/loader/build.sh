#!/bin/bash
# Build duchamp_xnu.bin. MMU off means device memory: no SIMD, strict alignment, no builtins.
# Extra arguments go to the compiler (e.g. -DXNU_CHECKPOINT=18, -DLOADER_WATCH=0).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ZIG="${ZIG:-$HOME/.local/zig-x86_64-macos-0.14.1/zig}"
CFLAGS="--target=aarch64-linux-gnu -ffreestanding -nostdlib -fno-builtin -fno-stack-protector -fno-pic -fno-pie -mgeneral-regs-only -mstrict-align -Os -Wall -Wextra"

cd "$HERE"
CFLAGS="$CFLAGS -DXNU_EPOCH=$(date +%s)"
set -- "-DXNU_EXTRA_ARGS=\"${XNU_EXTRA_ARGS:-}\"" "$@"
clang $CFLAGS "$@" -c start.S -o start.o
clang $CFLAGS "$@" -c duchamp_xnu.c -o duchamp_xnu.o
"$ZIG" ld.lld -T link.ld --build-id=none --oformat binary start.o duchamp_xnu.o -o duchamp_xnu.bin
ls -l duchamp_xnu.bin
