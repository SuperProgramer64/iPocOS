# iOS 16.7.16 · 20H392

The more mature iPocOS branch. On the POCO X6 Pro, tested builds reached SpringBoard, handled touch and display, associated with Wi-Fi, played speaker and Bluetooth A2DP audio, and drove the phone's haptics. The Mali-G615 rendered the iOS version of Grand Theft Auto: San Andreas during live gameplay. See [hardware results](../docs/hardware-results.md) for the exact builds, measurements and graphics limitations.

- [Original iPhone X IPSW reference](firmware.json) for build `20H392`.
- [Prepare and install the Android/iOS 16 dual boot from an original IPSW](../QUICKSTART.txt).
- [Study the GPU bring-up](../docs/gpu-g615-2026-11-07.md), the [display and pacing experiments](../docs/poco-60fps-research-2026-11-12.md), and [audio and haptics](../docs/poco-audio-haptics-2026-11-11.md).
- [Review the in-display fingerprint experiments](fingerprint/README.md). The final biometric build is experimental and has an unresolved unlock stall.

The branch archives the `duchamp` loader, selected user-space code and graphics tools, and the hardware patch based on XNU `8796.121.2`. [Source bases and hashes](../sources.json) identify the exact revision. The [XNU scripts](build/) require HakiOS build tools and external dependencies.
