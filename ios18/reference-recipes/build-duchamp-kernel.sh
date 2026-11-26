#!/bin/bash
set -euo pipefail
experiment='/path/to/ios18-workspace'
source_tree="$experiment/source/duchamp-xnu-11215"
legacy_tools='/path/to/hakios-xnu-kernel'
build_dir='/path/to/hakios-ios18-build'
[ -d "$source_tree/bsd" ]
[ -L /tmp/hakios-ios18-duchamp ] || ln -s "$source_tree" /tmp/hakios-ios18-duchamp
[ "$(readlink /tmp/hakios-ios18-duchamp)" = "$source_tree" ]
mkdir -p "$build_dir"
cd "$legacy_tools"
export XNU_SRC=/tmp/hakios-ios18-duchamp RC_DARWIN_KERNEL_VERSION=24.3.0
# Only xnu-build: make-kernel synchronizes/writes the OLD working tree and must not be used here.
exec ./xnu-build.sh -j4 MAKEJOBS=--jobs=4 \
 SRCROOT=/tmp/hakios-ios18-duchamp VERSDIR=/tmp/hakios-ios18-duchamp \
 OBJROOT="$build_dir/obj" SYMROOT="$build_dir/sym" DSTROOT="$build_dir/dst" \
 HAKIOS_PLATFORM_HEADERS=/Library/Developer/KDKs/KDK_26.6_25G72.kdk/System/Library/Frameworks/Kernel.framework/Versions/A/PrivateHeaders/platform \
 IIG=/Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/bin/iig "$@"
