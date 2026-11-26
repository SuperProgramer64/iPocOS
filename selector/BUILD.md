# iPocOS boot selector for POCO X6 Pro (duchamp)

For the terminal installer, see the [dualboot guide](DUALBOOT.md).

The reference installation boots iOS 16.7.16, Android and OrangeFox. It
includes a touch/volume-key picker, light and dark themes and a sleep
animation. The host scripts build or verify images locally. They do not flash.

## Build the portable selector

The guided installer uses the raw selector template from the
[GitHub release](https://github.com/SuperProgramer64/iPocOS/releases/tag/v0.1.0-alpha).
To rebuild it from source:

```sh
python3 -m pip install -r selector/requirements.txt
IPOCOS_OUTPUT_DIR="$PWD/build" python3 selector/build-splash.py --portable-template
```

The 2 MiB file contains the ARM64 selector, an original moon sprite and
the picker font. The storage configuration and extent table are empty.
Set `IPOCOS_SPRITE` to a 448×236 RGBA PNG to build with your own artwork.
The installer binds the template to a protected iOS 16 stage and wraps
it with the Android kernel from the intended slot. To assemble an image
without the menu:

```sh
python3 selector/portable_boot.py build/ipocos-dualboot-selector.img \
  boot_b-stock.img ios16-stage boot_b-candidate.img \
  --stock-sha256 "$STOCK_SHA256" --template-sha256 "$TEMPLATE_SHA256"
```

Set the hash variables from trusted inputs. See the [dual-boot guide](DUALBOOT.md)
for preparing the stage, your ROM's AVB requirements and verification.

## Build the earlier slot-specific selectors

Dependencies are Python 3.10+, Pillow, Clang with AArch64 support, LLD or
Zig that provides LLD, and the LZ4 CLI. Extract this source tree on a file
system with room for the build outputs. Supply these local inputs:

| Input | Purpose |
| --- | --- |
| Stock `boot_a` partition dump, 64 MiB | Original kernel and Android v4 header |
| Target iOS 16 stage JSON and XTBL | Maps the staged iOS boot payload on this specific phone |
| Cleaned 448×236 RGBA sprite | User-provided artwork for the animation |
| Optional compatible recovery boot image | Needed to build the slot B fallback |

For the existing shared-F2FS setup, `make-local-stage.py` combines the
staged payload with a pinned-file FIEMAP listing and the sha256 read on
the phone. Verify the extent listing again in Recovery after pinning and
syncing. Do not copy another phone's XTBL. The protected path generates its
own contiguous offsets without FIEMAP.

The current slot A builder checks the known stock image and the kernel hash.
A different ROM must be validated on its own. The standalone patcher accepts
an explicitly verified ROM hash and rejects incompatible payload layouts.

```sh
python3 -m pip install Pillow
export IPOCOS_WORKSPACE="$PWD"
export IPOCOS_STAGE_DIR="$PWD/local-stage"
export IPOCOS_STOCK_BOOT="$PWD/local-inputs/boot_a-stock.img"
export IPOCOS_SPRITE="$PWD/local-inputs/sprite.png"
export IPOCOS_OUTPUT_DIR="$PWD/build"
python3 selector/build-splash.py --slot-a
```

For slot B, also provide `IPOCOS_RECOVERY_BOOT` and
`IPOCOS_RECOVERY_SHA256`, then build with `--slot-b`. To build the optional
OrangeFox ramdisk patch, supply the original `init_boot_b`, the original
OrangeFox resource directory with `pages/reboot.xml` and
`pages/universal.xml`, the picker manifest and a new output file to
`selector/build-android-handoff.py`. Both slots need their own validated
inputs and stock backups.

To rewrap a same-layout stock kernel using an existing local slot A selector:

```sh
python3 selector/patch-boot.py local-inputs/boot_a-stock.img \
  build/poco-ipocos-paced-boot_a.img build/repacked-boot_a.img \
  --stock-sha256 HASH_FROM_A_TRUSTED_ROM_OR_BOOT_BACKUP \
  --template-sha256 HASH_FROM_LOCAL_BUILD_MANIFEST
```

The patcher keeps the partition length and the original Android kernel bytes,
verifies the round trip through LZ4, and refuses to overwrite the output. The
selector template carries a device-specific iOS extent map, so do not reuse
a template built for another phone. The installer and raw images used for
local hardware trials are not in this source package.

For MistOS installed in slot B, use its verified post-OTA `boot_b` image as
the stock input. Add `--target-slot b` to mark the intended destination in
the manifest. Keep the ROM's matching `init_boot_b` and `vendor_boot_b`. The
selector boots Android and Recovery from the active slot, while iOS 16
loads from the separate `hakios16` partition.

## 50/50 storage protection

`plan-storage.py` reads and checks both GPT copies in Recovery.
`prepare-protected-layout.py` uses that snapshot to create an offline 50/50
proposal with a half named `hakios16`. On the reference 512 GB Poco the halves
are 249.88 GB (232.72 GiB) each. `prepare-ios16-volume.py` prepares the
known iOS 16 payload, relative System/Data maps and the new Data marker
for that partition. Point `IPOCOS_STAGE_DIR` at its output to build dedicated
partition images. The boot picker verifies the exact partition bounds before
loading the staged payload. OrangeFox can be built to detect the dedicated
partition using `--protected-stage`.

The reference Poco used a clean Android format after the 50/50 split and
iOS restore. Recovery verified the two GPT copies, both F2FS superblocks
and the iOS readback after the wipe. See the
[protection guide](storage-protection.md) for the clean format
sequence and the separate procedure for preserving Android userdata.
Use `audit-rom.py` before a later Android ROM update to find
boot, userdata, GPT and iOS partition targets. Device-wide writes need an
off-device recovery backup.

The source bundle contains Inter under the SIL Open Font License and contains
no stock Android kernel, iOS firmware, user sprite, GPT snapshot or data volume.
