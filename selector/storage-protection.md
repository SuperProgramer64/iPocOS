# Protecting iOS 16 from Android maintenance

On the original layout, the iOS 16 boot source and HFS+ Data live inside Android's F2FS
userdata. A format of userdata will discard them even though their directory
name is different. An Android ROM package can also replace boot partitions
independently of userdata.

## Physical boundary

The real UFS GPT lists 499,759,677,440 bytes in userdata. Dividing that
range equally gives 249,879,838,720 bytes (249.88 GB / 232.72 GiB) per
system. Both halves keep their exact size at the GPT layer. F2FS can round
its internal data area down to a segment boundary inside the Android half.
Fixed partitions remain outside this split.

| Proposed owner | First 4096-byte LBA | Last LBA |
| --- | ---: | ---: |
| Android userdata | 2,945,024 | 63,950,843 |
| iOS volumes | 63,950,844 | 124,956,663 |

The verified primary and backup GPT copies and their equal split were
saved locally. The existing F2FS usage in Recovery was about 237.7 GiB,
including iOS. It exceeds the Android target even before overprovision.
Copy the active iOS files away and verify the copies before shrinking.
The archive also needs a recoverable copy of Android's encrypted userdata
and associated metadata. A raw userdata image alone is about 500 GB.
The connected host volumes do not currently have that much free space
on a single volume for a dry run.

A backup and restore rehearsal comes first. Reduce a copy of the F2FS
filesystem, verify it is mountable and retains the encrypted data, and
only then plan the GPT change for this disk. Move iOS System, Data and the
selector payload outside userdata. The offline build already looks up
`hakios16` by GPT name, checks exact partition bounds and uses the generated
relative extent maps. Keep the existing HFS+ image intact in the backup;
its final marker changes only in the separate target copy. The offline
checks passed in the loader's GPT parser and the kernel's Data marker
reader. Android and iOS boot, plus an Android-only wipe, still need to be
verified on a disposable setup before migration with personal data.

## Clean Android installation

When the owner has chosen to erase Android, a fresh F2FS filesystem can
replace the old one after the split. This skips the encrypted F2FS shrink
and discards Android apps, settings and internal media. First verify an
off-device copy of the iOS boot payload, System and the full HFS+ Data
image. Apply and verify both GPT copies, then restart Recovery so it sees
the new boundaries. Restore and verify iOS in `hakios16` before formatting
the Android `userdata` node. Read both F2FS superblocks and check their
geometry against the new Android boundary. Finally verify the iOS volume
and boot both entries in the picker.

## ROM and recovery behavior

- Android and the supported OrangeFox build should omit the iOS partition
  from automatic mounts, formatting targets and discard ranges.
- Keep a slot-A Android package and audit its partition list before flashing.
  A compatible package leaves the iOS partitions, `boot_b`, and
  `init_boot_b` intact. An A/B OTA or ROM that replaces slot B needs different
  packaging or a verified recovery plan. A wipe of userdata then stays inside
  Android's new physical boundary.
- Keep off-device copies of the picker and handoff images with their hashes.
  They can restore `boot_b` and `init_boot_b` if a ROM overwrites the picker.
- An unlocked bootloader and an arbitrary privileged ROM can still overwrite
  the whole UFS LUN or replace GPT. An Android fstab rule cannot protect
  against that. Protection here means keeping ordinary, compatible wipes
  and flashes inside the Android partitions, plus a recoverable backup.

For each recovery install or update, run `audit-rom.py ROM.zip --device
duchamp --current-slot a` with the slot that Recovery actually booted.
Check the ROM's release instructions and recovery signing keys. The audit
lists firmware and boot targets and reports whether an OTA is full or
incremental. Keep both GPT backups, the current iOS image and the original
Android boot images for comparison and recovery. Compare both GPT copies
and the iOS hashes in Recovery after the update and before booting iOS.
On the reference Poco, `plan-storage.py` can read the split again without
proposing a second split of the smaller Android partition.

## Reference Poco trial

The Android reset route was used on the reference 512 GB Poco. Recovery
recognized both 249.88 GB halves. The iOS boot payload, APFS System and
128 GiB HFS+ Data were restored and compared with their backups. Both F2FS
superblocks reported 249,879,822,336 bytes after the Android format. The iOS
boot payload, System, first GiB of Data and Data marker matched at readback
after that format. The HFS+ Data volume retains its original 128 GiB size.
The owner then confirmed that iOS reached the existing lock screen and
HyperOS reached its first-run setup from iPocOS. Recovery confirmed the
Android capacity. Android had yet to expose ADB during setup, so Android's
free space after first boot remained unmeasured.

The owner reported that HyperOS still displayed 512 GB and counted about
half as used. The GPT and F2FS measurements above describe Android's write
boundary. Compare the HyperOS display with `df -k /data /system` once
authorized ADB is available. AOSP exposes both the internal block device
size and a rounded estimate based on `/data` plus `/system`. Check which
source the installed HyperOS build uses before changing the storage UI.

## Capacity in both systems

The physical UFS LUN on this device is 511,839,305,728 bytes. The two
249,879,838,720-byte assignments divide the original userdata range.
Android's storage screen should report its writable volume. Compare it
with the mounted `/data` filesystem when testing a replacement ROM.

`prepare-ios16-volume.py --grow-data` stages a larger extent map without
writing to the Poco. The matching HFS+ target on this layout is
243,719,450,624 bytes after reserving room for System, the boot payload
and the final 4 KiB marker. A Mac test grew a journaled, case-sensitive
HFS+ image with this marker arrangement and verified the existing file
and marker by readback. Test the resize against a current verified backup
before using the larger map on the reference Poco.

## MistOS 5.1 Android 17 trial in OrangeFox

The signed full OTA for `duchamp` passed package and payload metadata
verification after adding the release certificate from the matching MistOS
recovery to the OrangeFox session. The package also expects the preloader
mappings provided by that recovery. OrangeFox reproduced the same failure
from USB sideload and from a verified local copy, before the first payload
operation. The native MistOS updater stopped with a segmentation fault
when run inside the current OrangeFox Android 14 environment.

The first failure in the OrangeFox updater was `DM_TABLE_LOAD: Device or
resource busy` for `odm_b-cow-img`. The subsequent missing snapshot file for
`odm_b` appeared after cleanup began. OrangeFox mounts the F2FS filesystem
directly on the Android block device for both `/data` and the `/sdcard`
bind. A read-only map of that device reproduced the kernel error. After
mounting F2FS read-only through a device-mapper target with offset zero,
a second map of the same Android partition succeeded.

The full install used the same map in read-write mode and kept the
verified ZIP in recovery RAM. OrangeFox applied 2,139 operations, verified
the installed filesystems and completed post-install. It set slot B
active. The ROM replaced boot, init boot, vendor boot and firmware for B.
The two GPT copies and both physical storage bounds matched their
pre-install readbacks. The slot A picker, OrangeFox and firmware matched
their original hashes. The iOS boot payload, APFS System, marker and the
entire 128 GiB HFS+ Data volume also matched the pre-install hashes. The
staged slot B picker wraps the original MistOS kernel and still needs a
hardware boot test.

The full OTA scheduled an Android factory reset on first reboot through
the Android bootloader message. The matching recovery fstab points
`/data` to Android `userdata` and `/metadata` to Android metadata. The iOS
volumes are contained in the separate `hakios16` partition.
After the reboot, the owner confirmed that the MistOS setup assistant
appeared on the Poco.

The first Setup Wizard attempt stalled on a grey screen. After rebooting,
Android reported setup complete. Its live logs recorded fingerprint
enrollment from Settings and successful fingerprint authentication.
Fastboot in active slot B then reported `unlocked: no`, `secure: yes` and
both slots marked successful. The prepared iPocOS image was kept on the
host. The device rebooted with the installed MistOS boot image.

The Poco subsequently booted the existing iPocOS picker and OrangeFox
from slot A. OrangeFox reported an orange Verified Boot state. The
installed MistOS boot image in B still matches the OTA and carries an
AVB footer verified through the signed slot B metadata. The locally
wrapped picker is staged in recovery RAM and still needs a compatible
boot chain on B.

OrangeFox on A failed to decrypt the Android metadata after MistOS
initialized its encrypted data volume. The recovery left `/data`
unmounted and showed its own `Fox` folder in `/sdcard`. MistOS can
access its storage when booted normally. Use the correct Android
storage stack before testing recovery access to that volume.

On the reference Poco, OrangeFox and MistOS shipped identical KeyMint,
Gatekeeper and TEE supplicant binaries. Recovery had mounted the five
MediaTek support volumes by the time KeyMint returned `-33` during
metadata decryption. Using the MistOS data and metadata fstab entries in
recovery RAM removed the conflicting legacy settings. KeyMint returned
`-33` again and `/data` stayed unmounted. The original recovery
configuration was restored. This rules out the conflicting fstab entries
as the sole cause.

The vendor TEE logger, run with its output in recovery RAM, showed that
KeyMint opened its secure-storage support file. It then reported
`EVP_DecryptFinal_ex error` and returned `INVALID_KEY_BLOB (-33)`. The TEE
firmware read from slot B matched MistOS, while slot A still used the
earlier firmware. Verified Boot also reported different states in A and
B. These observations identify where authentication fails. They do not
isolate which input to KeyMint differs. A PIN prompt or fstab-only patch
cannot repair a rejection at this stage. The same phone running MistOS
from B mounted `/data` and exposed Download, DCIM and Documents after
the owner unlocked it.

### Signed slot B selector and recovery

The AVB key in the MistOS boot chain matches the public AOSP RSA-4096
development key. The selector built for B uses that key and retains the
stock boot descriptor's partition name, properties and rollback index.
On the Poco, the signed selector displayed iPocOS and started MistOS
directly from the Android card. MistOS reported slot B, verified boot
`green`, completed setup and a mounted data volume.

For recovery, retain MistOS's normal vendor ramdisk, DTB and bootconfig.
Use the OrangeFox recovery fragment with MistOS's /data configuration
and its kernel module indexes and load order. The first hybrid recovery
looped at boot with the older OrangeFox module lists. The revision that
uses the MistOS lists booted OrangeFox in B in verified boot state
`green`. Its signed vbmeta retains the original key, verification flags,
rollback index and all other descriptors. Only the vendor boot digest and
hashed length differ.

The installed recovery successfully decrypted the Android volume metadata.
After the phone's normal PIN prompt, OrangeFox reported that user 0 was
decrypted. `/sdcard` and `/data/media/0` opened the same Downloads, DCIM and
Documents directories. The iPocOS and OrangeFox boot chain on A remains
the recovery fallback. The exact original MistOS `vendor_boot_b` and
`vbmeta_b` were backed up before replacement.
