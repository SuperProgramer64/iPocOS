# Guided installer inputs

The installer opens an original iPhone X iOS 16.7.16 IPSW locally and builds the Apple System and Cryptex files into a raw APFS volume. It formats a new HFS+ Data image and builds a separate iPocOS overlay.

- `duchamp-core.xz` contains the loader and local XNU build used by the archived iOS 16 selector payload. The installer adds the System extent metadata, a new Data map, the overlay and the Android kernel read from the target's boot partition. See the [loader source](../loader/) and the [XNU base and patch](../../sources.json).
- `hardware.zip` contains the port's stage0, initialization program, graphics and board support components and selected configuration. Apple launch job definitions come from the user's firmware. Persistent user Data, Wi-Fi calibration from the original device and the experimental account, pairing and biometric overlays are absent.
- `mkapfs.py` is the HakiOS image writer from revision `87bf4851bcc9cbb24fd79997820aa3661abe4ea5`. License texts are included here. [HakiOS source](https://github.com/oosexgang/hakios-xnu-kernel)
- `selector.xz` is the compressed public selector template. [Build instructions](../../selector/BUILD.md)

On Linux, the installer compiles a pinned version of [apfs-fuse](https://github.com/sgan81/apfs-fuse/tree/66b86bd525e8cb90f9012543be89b1f092b75cf3) in the working folder to open Apple volumes read-only. It uses Ubuntu's hfsprogs to format the empty Data image as a regular file. The [quick start](../../QUICKSTART.txt) lists the packages.

This profile needs a first-boot test on a compatible POCO. iOS 18 has a separate experimental packaging workflow.
