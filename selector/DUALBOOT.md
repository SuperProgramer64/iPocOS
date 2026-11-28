# Install iPocOS

On macOS or Linux, follow the [quick start](../QUICKSTART.txt) and run `./install.sh`. The guided installer accepts the original iPhone X IPSW and prepares the port locally. The numbered menu below is for manual installation with already prepared inputs.

The guided clean install targets the **512 GB POCO X6 Pro** (`duchamp`) and the reference 4 KiB UFS layout. It divides the existing `userdata` space in half. Your installed Android ROM uses a new F2FS `userdata`, and iOS 16 uses a separate `hakios16` partition. The selector is installed in `boot_b` and offers Android, iOS 16 and Recovery.

**Formatting erases Android apps, settings and internal files.** Back up the data to another device and check that you can enter a compatible OrangeFox independently of `boot_b`. The installer writes and checks both GPT copies. Power or USB loss during the change can require recovery from the saved tables.

## Prepare the inputs

Use Python 3.10+, ADB, LZ4 and a local working directory on macOS or Linux. The prebuilt selector avoids a loader compilation step. If you build it from source, also install Pillow, an AArch64-capable Clang and LLD or Zig. Use `ZIG`, `LD_LLD` and `LZ4` to specify custom tool paths. If your ROM uses AVB, install `avbtool` or set `AVBTOOL` to its path.

| Input | What you need |
| --- | --- |
| Selector template | `ipocos-dualboot-selector.img` and its checksum in `SHA256SUMS` from the [GitHub release](https://github.com/SuperProgramer64/iPocOS/releases/tag/v0.1.0-alpha). Leave the prompt blank to build the same type of template locally. |
| iOS 16 boot payload | A locally obtained or built ARM64 payload for the iOS 16 selector profile. Supply its SHA-256. Pressing Enter selects the [archived reference hash](prepare-ios16-volume.py) for `boot16-selector-v1.bin` (91,205,632 bytes). |
| iOS 16 System APFS | A raw APFS image from the same build (6,067,331,072 bytes in the reference profile). Its size and first-block CRC must match the payload's extent table. |
| iOS 16 Data HFS+ | An HFS+ volume sized to match your port's Data table (128 GiB in the reference profile), raw or gzip-compressed. Use a clean Data image for a fresh install. |
| Original Android `boot_b` | A 64 MiB partition image with a supported boot v4 and no inline ramdisk, from the Android ROM that is installed in slot B. The installer checks its SHA-256 against a trusted backup or source and against the phone before repartitioning. |
| Signed candidate and AVB public key | For a ROM using AVB, provide the locally assembled `boot_b` signed by your ROM's trusted AVB chain and the public verification key. The installer verifies the signature and compares the boot header and kernel with the candidate. |

Get the original iPhone X IPSW for build `20H392` from Apple. [Firmware reference](../ios16/firmware.json)

The guided Mac installer combines the original Apple firmware with the Duchamp components in this repository. The manual menu expects you to supply the prepared images listed above.

The downloadable selector is a **raw ARM64 template** with empty storage metadata. Use it as input to option **2**. That step binds it to your GPT and iOS 16 payload, adds your Android kernel, and writes a 64 MiB Android boot v4 candidate. Flash the locally built and verified candidate through the workflow below.

## Run the menu

```sh
python3 ipocos.py
```

For a source build of the selector, first run `python3 -m pip install -r selector/requirements.txt`. Paste or drag paths into the menu. Use the same working directory throughout the installation.

1. Enter OrangeFox and check that `adb devices -l` shows the POCO in `recovery`. Use **1** to back up both GPT copies and generate the 50/50 plan. Check the capacities and keep an external copy of `gpt-original`.
2. Use **2** to stage the iOS 16 payload and build the candidate for slot B. Keep the input files in their original paths after this step. If the ROM uses AVB, sign the locally assembled candidate before proceeding.
3. Use **3** to apply the proposed GPT. The menu checks the original tables, the current `boot_b` and the candidate. It writes the backup copy first, then the primary copy, and reads both back. The phone reboots into Recovery to reload the layout.
4. Use **4** to format the Android half. The tool checks the block devices and Recovery's `fstab` before calling OrangeFox, then reads both F2FS superblocks and checks their bounds.
5. Use **5** to write and read back the boot payload, System, Data and the Data marker. Keep ADB connected during the transfer. Data verification time depends on volume size and USB speed.
6. Use **6** to save the original `boot_b`, install the candidate and verify it by readback. The other Android boot components stay in their existing partitions. Boot slot B and test iOS 16 with your passcode, then Android and Recovery from the selector.

If Recovery opened from slot A, select B after option **6** confirms the `boot_b` checksum. Replace `PHONE_SERIAL` with the value from `fastboot devices -l`.

```sh
adb -s PHONE_SERIAL reboot bootloader
fastboot devices -l
fastboot -s PHONE_SERIAL getvar product
fastboot -s PHONE_SERIAL set_active b
fastboot -s PHONE_SERIAL getvar current-slot
fastboot -s PHONE_SERIAL reboot
```

Check that the product is `duchamp` and the active slot is `b`. If B fails to boot, return to Fastboot and select A if its bootability was previously verified. The working directory contains `boot_b-original.img` for restoring the original slot B image.

Option **7** restores the original GPT copies if option **3** finished and Android formatting has yet to begin. After formatting, data recovery requires your Android backup. Option **8** inspects an Android ROM ZIP offline for updates that could replace boot files, tables or volumes.

## OrangeFox reports userdata is in use

The installer checks OrangeFox mounts and block devices before rewriting the GPT or formatting Android. The error lists any mounts and mappings it finds. A mapping such as `dm-6 (userdata)` can remain even after OrangeFox unmounts Data. The bootloader check is separate.

1. Reboot into OrangeFox again and cancel its Data decryption prompt if it appears.
2. In Mount, leave Data and Metadata unchecked and disable MTP.
3. Run the installer again with the same work folder. If the mapping persists, save the exact installer message and stop there.

## HyperOS slot B loops before the menu

On an unlocked POCO where the unsigned selector is already installed, open
OrangeFox and use the same work folder with `./install.sh --repair-slot-b`.
The installer verifies the selector and iOS boot area, saves the exact
original `vbmeta_b` and, after you confirm, disables AVB verification on
slot B. Select B in OrangeFox and reboot. Slot A remains available.

For a clean install that needs the same AVB setting, run
`./install.sh --unsigned-slot-b`. This option matches the saved Android
boot to the live slot B chain and applies the AVB change after the selector
has passed readback. The normal installer preserves the existing policy.

For a reboot loop after a completed install, note whether the selector appeared and which entry you used. If you can still enter OrangeFox, collect the previous boot logs when present.

```sh
adb shell 'ls -l /sys/fs/pstore'
adb pull /sys/fs/pstore ./ipocos-pstore
```

## iOS 18.6.2

Option **9** packages an experimental iOS 18 boot image on the computer. Use the published `ipocos-ios18-loader.img` or compile the loader locally. Bring a compatible Duchamp XNU, the boot APFS volumes, the Recovery kernel and the XTBL maps for your device. The iOS 18 trial used separately mapped files in Android storage. See the [iOS 18 guide](../ios18/README.md) for those inputs. Running iOS 18 alongside the 50/50 iOS 16 install remains unverified.

## Verification

Run `python3 -m unittest discover -s tests` on the host. The original GPT and stage were reproduced offline, and the portable selector was bound to a compatible Android boot and the archived iOS 16 stage. The assembled image was decompressed and its original Android kernel and local iOS map were checked. End-to-end hardware testing of this release still requires a phone.
