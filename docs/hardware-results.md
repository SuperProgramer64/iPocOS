# Hardware results on the POCO X6 Pro

All hardware results below refer to a physical POCO X6 Pro (`duchamp`) with a MediaTek Dimensity 8300-Ultra and Mali-G615 MC6. The port boots Darwin/XNU and iOS user space directly. The graphics stack translates graphics APIs and shaders and submits work to the phone's GPU.

## iOS 16.7.16

The iOS 16 branch reached interactive SpringBoard sessions, display and touch, Wi-Fi, audio, haptics and active 3D gameplay. The [Wi-Fi record](poco-wifi-estado-2026-11-11.md) and [audio and haptics record](poco-audio-haptics-2026-11-11.md) identify the individual checkpoints. These results come from multiple builds. Long-term daily-driver stability and the final fingerprint branch remain unverified.

The initial CSF bring-up tested GPU virtual memory, buffer binding, tiler heap setup and queue submission. The early Metal path rendered through AdrenoMetal, metal2vulkan and PanVK. The later GTA experiments used OpenGL ES through ANGLE to the Metal frontend, then compiled Metal AIR to NIR and Valhall GPU code using Mesa's Gallium/Panfrost backend. This is distinct from the software register model used for host tests. [GPU bring-up log](gpu-g615-2026-11-07.md)

### Grand Theft Auto: San Andreas

The team played Rockstar's iOS release in a live, manually controlled scene. Separate experiments covered build `2.02.11` and the updated `2.2.21` with changes to asynchronous Metal pipeline creation and callback dispatch. The updated game reached gameplay after the sign-in window was restored.

| Capture | App presents | Duration | Presents/s | Median interval | p95 interval |
| --- | ---: | ---: | ---: | ---: | ---: |
| November 16, `gpu140-games` | 716 | 30.513 s | 23.47 | — | — |
| November 17, frame limiter on | 852 | 29.971 s | 28.43 | 34.05 ms | 44.11 ms |
| November 17, frame limiter off | 928 | 29.999 s | 30.93 | 33.43 ms | 41.98 ms |

Rates are calculated from the game's submitted-present counter. The November 17 runs polled it every 2 ms. Scenes were played manually and varied between recordings. A separate pause-screen sample measured 59.65 presents/s and is excluded from gameplay results. Camera and pedestrian stutter and some distorted geometry were still visible. No panel scanout rate or comparative speedup is inferred.

The thermal measurements came from several windows. During a separate 31.60-second November 16 gameplay sample, the **GPU sensor read 61–67 °C** (64 °C median) at **820–1,400 MHz** (1,319 MHz median). The **battery measured 32 °C** at the final inspection of that test. In the later uncapped gameplay run the **GPU sensor read 68–73 °C**. These short samples describe the runs measured. The other hardware notes also record warmer readings in different workloads.

### Related work

Research checked on November 26, 2026.

| Project | What the published record shows |
| --- | --- |
| [HakiOS Alioth](https://github.com/xiongnemo/hakios-alioth#games) | GPU-backed iOS gaming on a POCO F3 with Adreno 650. The project reports Minecraft PE in a world at 60 fps and The Sims 3 Ambitions in-game at 62 fps using OpenGL ES. |
| [HakiOS Redwood FAQ](https://hackios-web.vercel.app/en/faq) | GPU-backed system composition on a Snapdragon POCO. The FAQ does not claim game support for that configuration. |
| [UniXNU AdrenoMetal](https://github.com/UniXNU/AdrenoMetal) | GPU composition verified on the Xiaomi Pad 6S Pro's Adreno 740, using a Metal frontend and Vulkan/Turnip. |
| [Redfin / ios-redfin](https://github.com/DenialOfGravity/ios-redfin) | iOS 16.7.16 on the Pixel 5 with an Adreno 620. Its SweetMetal2 work and FPC integration served as references. |
| [VivaOS / ios-viva](https://github.com/Nik300/ios-viva/tree/viva) and [Viva GPU / MaliMetal](https://github.com/Nik300/viva-gpu) | The Redmi Note 11 Pro 4G port runs iOS 16.7.16 on MediaTek with a Mali-G57. Its separate graphics driver informed iPocOS's direct Metal path. |
| [Open Mapple](https://github.com/open-mapple/manifest) | Related MediaTek/Mali XNU work, including iOS graphics over Mesa and AIR-to-NIR translation. |
| [Bergamota / Chlorophyll](https://github.com/ry-diffusion/Chlorophyll) | An iOS 18 Metal driver for the POCO F1's Adreno 630 using AIR, NIR and freedreno. |
| [touchHLE](https://touchhle.org/faq.html) and [Cycada](https://www.cs.columbia.edu/~alduaij/pubs/cycada-graphics-middleware.pdf) | Earlier work running iOS applications on other platforms through emulation or binary compatibility. |

Published comparison results establish prior 3D gameplay on XNU-based phone ports. This review found no comparable public GTA: San Andreas run on a bare-metal POCO X6 Pro with Mali-G615. The scope of the iPocOS result is the tested device, title, and graphics path.

## iOS 18.6.2

The iOS 18 branch reached SpringBoard, associated with a WPA2 network and obtained IPv4, generated original lock-screen and home-screen wallpaper assets, and reached audible speaker playback. The [revision-by-revision record](../ios18/progress.md) describes where it still needed work, including home-screen wallpaper transitions, audio continuity, and Bluetooth pairing. The GTA gameplay measurements on this page belong to iOS 16.
