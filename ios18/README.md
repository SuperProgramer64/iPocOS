# iOS 18.6.2 · 22G100

The iOS 18 port uses XNU `11215.81.4` with its own boot loader, profile and user-space configuration. It reached SpringBoard, WPA2 association and IPv4, demonstrated both stock wallpaper asset variants, and produced audible speaker output during the v26 trial. Audio continuity and Bluetooth pairing remained open. [Hardware results](../docs/hardware-results.md#ios-1862) · [Revision history through v27](progress.md)

- [Loader sources](loader/) and [loader build script](build-loader.sh).
- [Extraction and packaging recipes](reference-recipes/) and [diagnostic tools](tools/).
- [Reference overlay configuration](overlay-config/), [IPSW build](firmware.json) and [source bases and checksums](../sources.json).

The reference scripts used Clang, LLD or Zig, Xcode and HakiOS build dependencies. The hardware patch can be inspected with `git apply --check` against its specified XNU base. A complete rebuild from the stock IPSW requires additional parts from the original port environment.

## Package with the installer

1. Download `ipocos-ios18-loader.img` and `SHA256SUMS` from the [GitHub release](https://github.com/SuperProgramer64/iPocOS/releases/tag/v0.1.0-alpha), or build the loader locally with `sh ios18/build-loader.sh OUTPUT` and Clang plus LLD or Zig.
2. Run `python3 ipocos.py` and select **9**. Drop the raw loader and enter its SHA-256. Leave the loader prompt blank to compile locally.
3. Provide your locally built Duchamp XNU, profile-matched `md0.apfs`, your Redwood `md1.apfs` overlay, the uncompressed ARM64 Image from compatible Recovery, and the current System and Data XTBL maps. Use your own original IPSW as the firmware input for that build.

The [reference recipes](reference-recipes/) show how the hardware trial placed System and HFS+ Data in separate files, kept their physical extents stable, and verified their offsets and hashes. Use maps from the same storage layout that will run the trial.

The option writes an experimental Android boot v4 candidate in the working directory and checks the packaged components after decompression. This step runs offline. Any hardware deployment still depends on the trust chain and Recovery setup for that ROM.
