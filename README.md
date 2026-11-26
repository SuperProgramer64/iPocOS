![iPocOS banner showing the front and back of a black POCO X6 Pro, with the Apple boot logo on its screen](assets/ipocos-banner.png)

# iPocOS

A bare-metal port of **iOS 16.7.16** and **iOS 18.6.2** to the **POCO X6 Pro** (`duchamp`, MediaTek Dimensity 8300-Ultra), with a touch-selectable Android/iOS 16 dual boot and hardware-accelerated graphics on the **Arm Mali-G615 MC6**.

## What ran on the POCO

- **iOS 16.7.16 (`20H392`)** was the more mature branch. It reached SpringBoard and supported interactive sessions with touch, graphics, Wi-Fi, audio and haptics across tested builds. A tested Bluetooth build played A2DP audio. Wi-Fi association, DHCP and internet traffic were checked in hardware. [iOS 16 release history](ios16/README.md) · [Wi-Fi findings](docs/poco-wifi-estado-2026-11-11.md) · [Audio and haptics](docs/poco-audio-haptics-2026-11-11.md)
- **The iOS version of Grand Theft Auto: San Andreas reached live, user-controlled 3D gameplay.** The November 17 sessions measured **28.43 and 30.93 app presents per second** over roughly 30 seconds each. Rendering ran on the physical Mali GPU through ANGLE, the Metal frontend, and Mesa's NIR/Gallium/Panfrost backend. An earlier game run recorded **32 °C battery temperature** at its final inspection. Frame pacing and some scene rendering still needed work. [Gameplay and thermal measurements](docs/hardware-results.md)
- **iOS 18.6.2 (`22G100`)** also reached SpringBoard on hardware. The team brought up WPA2 association and IPv4, the original lock-screen wallpaper, and audible speaker output. Speaker playback stuttered and Bluetooth discovery and pairing remained open. [iOS 18 trial log](ios18/progress.md)
- **Optical fingerprint research** reached the sensor transport and display illumination experiments. The last experimental biometric build stalled around unlock. The sensor patches and the BiometricKit failure record are archived for further work. [Fingerprint notes](ios16/fingerprint/README.md)

Other ports have also run 3D iOS games on Android hardware. The POCO F3 port documents Minecraft PE and The Sims 3 on Adreno. iPocOS adds a documented **GTA: San Andreas gameplay result on this MediaTek/Mali platform**. [Related work and comparison](docs/hardware-results.md#related-work)

## Downloads and installation

- [GitHub release and SHA-256 checksums](https://github.com/SuperProgramer64/iPocOS/releases/tag/v0.1.0-alpha). The two `.img` files are inputs for local packaging. Use the installer to assemble a final boot image for your ROM and storage layout.
- [Quick start with commands and Apple IPSW downloads](QUICKSTART.txt). Plain text for the 512 GB POCO X6 Pro.
- [Android + iOS 16 dual-boot guide](selector/DUALBOOT.md). Run `python3 ipocos.py` for the guided 50/50 partition plan, local image assembly, Recovery installation and readback checks.
- [iOS 18 experimental packaging guide](ios18/README.md). Installation alongside the iOS 16 50/50 layout still requires hardware validation.
- [Selector build instructions](selector/BUILD.md) and [kernel source bases](sources.json). The XNU patches and recipes preserve substantial work from both branches. A complete build from a clean checkout and an original IPSW still requires components from the original port environment.

Bring your own Android ROM and get the original IPSW from Apple. [iOS 16 firmware reference](ios16/firmware.json) · [iOS 18 firmware reference](ios18/firmware.json)

The local port build provides the kernel, overlay, and compatible volume images used by the installer.

## Credits

- HakiOS provided the XNU-on-phone foundation and the Redwood user-space lineage. [HakiOS / OOSEX GANG](https://github.com/oosexgang/hakios-xnu-kernel)
- `ios-sweet` is a reference for the iPhone X iOS 16 user space and boot/storage bring-up. [dipa-studio / ios-sweet](https://github.com/dipa-studio/ios-sweet)
- DenialOfGravity's Pixel 5 port was a reference for SweetMetal2 performance work and for the FPC biometric integration research. [Redfin / ios-redfin](https://github.com/DenialOfGravity/ios-redfin)
- Nik300's VivaOS port for the Redmi Note 11 Pro 4G provided a MediaTek/XNU reference. Its VivaDisplay layout work informed the iOS 18 status bar and Dynamic Island. [VivaOS / ios-viva, MediaTek branch](https://github.com/Nik300/ios-viva/tree/viva)
- Viva GPU, also called MaliMetal, provided the direct Metal AIR-to-NIR architecture that iPocOS adapted to the Mali-G615. Its Mesa Gallium/Panfrost path runs on the Mali-G57 in VivaOS. [Nik300 / viva-gpu](https://github.com/Nik300/viva-gpu) · [Mesa Panfrost](https://docs.mesa3d.org/drivers/panfrost.html)
- UniXNU's AdrenoMetal and steelbrain's metal2vulkan were used in early Metal bring-up, alongside Mesa's PanVK and Valhall compiler work. [UniXNU AdrenoMetal](https://github.com/UniXNU/AdrenoMetal) · [metal2vulkan](https://github.com/steelbrain/metal2vulkan)
- Open Mapple's MediaTek port provided cross-checks for the audio HAL, Bluetooth service, and graphics stack. Linux Panthor and Xiaomi's published kernel sources provided hardware references. OrangeFox Recovery supported the device workflow. [Open Mapple](https://github.com/open-mapple/manifest) · [Linux Panthor](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/panthor) · [Xiaomi kernel sources](https://github.com/MiCode/Xiaomi_Kernel_OpenSource) · [OrangeFox](https://orangefox.download/)
- DuchampReborn provided device display and cutout data used in the iOS 18 layout work. Codex, Claude and Antigravity assisted with research, implementation and debugging. The device owner ran and verified physical tests. [DuchampReborn device tree](https://github.com/DuchampReborn/device_xiaomi_duchamp)
- The kernel patches retain their [Apple XNU](https://github.com/apple-oss-distributions/xnu) license notices. Inter uses the [SIL Open Font License](selector/fonts/Inter-OFL.txt). The project banner is a generated illustration. [Visual references](assets/REFERENCES.md)
