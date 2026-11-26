# POCO frame pacing research, November 12, 2026

This snapshot compares the project's phone measurements with published work on Panthor, Mesa and Mali. It describes the GPU path at that date. The [later GTA tests](hardware-results.md) use a different backend and workload.

## Measurements from the phone

1. **GPU frequency and missed presents.** In YouTube, the GPU spent roughly five seconds each at 1,400 and 820 MHz. Presentation changes ran at 48–54/s at 1,400 MHz and 36–38/s at 820 MHz. Occupancy stayed near 45% at 820 MHz when CPU and GPU work ran in series, giving the governor little reason to increase frequency.
2. **CPU frequency changes.** One domain moved between 600 and 3,200 MHz 125–153 times per five seconds, while the A510 domain stayed at 480 MHz with 74% load. `backboardd` averaged 130% of one core, about half in the kernel.
3. **CoreAnimation waits.** `waitUntilScheduled` reached 187 ms, with a 1.2 ms mean. A first-use pipeline compile was one possible explanation.
4. **CPU-side GPU drains.** Six `hp_retire(c,1)` call sites were identified. The alternate drain policy and counters were prepared for a physical comparison.
5. **90-degree rotation.** An incomplete benchmark measured 10.0 ms per rotated frame versus 0.9 ms without rotation. USB disconnected after two rows. This path applies to landscape apps and fullscreen video.

The stack already used Mesa 26.3.0-rc3, including PanVK's framebuffer redesign from 26.1. The cited MSAA results on a MediaTek Chromebook were 590 to 2,605 fps at 2× and 96 to 2,483 fps at 16× in a benchmark. Those results concern the MSAA path.

## References and proposed checks

| Reference | How it informed the work |
| --- | --- |
| [Panthor scheduler](https://lists.freedesktop.org/archives/dri-devel/2024-February/441471.html) | The firmware can schedule without a software tick when there are enough slots. Count `backboardd` CSF groups and the available slots. |
| [Panthor at XDC 2025](https://indico.freedesktop.org/event/10/contributions/407/attachments/242/325/XDC%202025%20final.pdf) | Real-time group priority, DVFS, performance counters and tracing informed the compositor priority experiment. |
| [Panthor huge pages](https://lkml.iu.edu/2512.1/06125.html) | Align and batch buffer mappings where 2 MiB pages fit the workload. The existing path made roughly 16 unmaps per second. |
| [PanVK incremental rendering](https://gitlab.freedesktop.org/mesa/mesa/-/merge_requests/31941) and [tiler heap notes](https://lists.freedesktop.org/archives/lima/2024-April/001267.html) | Check heap pressure and incremental rendering on slow frames. |
| [Arm on Mali synchronization](https://developer.arm.com/community/arm-community-blogs/b/mobile-graphics-and-gaming-blog/posts/vulkan-synchronization-how-pipeline-barriers-map-to-mali-gpu-hardware) and [Khronos on waiting for idle](https://docs.vulkan.org/samples/latest/samples/performance/wait_idle/README.html) | Review broad barriers in rotation and shadow copies. Measure waits and their fence dependencies. |
| [Arm graphics guidance](https://developer.arm.com/community/arm-community-blogs/b/mobile-graphics-and-gaming-blog/posts/new-developer-guide-arm-mali-application-developer-best-practices) | Consider transaction elimination and AFBC for suitable intermediate images. Imported CoreAnimation surfaces are linear, and MediaTek scanout support for AFBC remains unverified. |
| [Android Frame Pacing](https://developer.android.com/games/develop/vulkan/frame-pacing-extensions) | Check whether synchronization near vblank delays a ready frame. The presenter had a two-entry queue and a thread at priority 92. |

Priorities for measurement were a presentation-aware GPU frequency floor with thermal limits in place, a drain-policy A/B test (0 versus 7), CPU governor hysteresis, per-selector `backboardd` `csf_requests` counts, pipeline cache behavior after warmup, GPU group priority, and the use of rotated copy for individual landscape frames. The proposed YouTube target of 55–60 changes/s was a test target, and needs measured confirmation. The firmware slot count and priority support on this unit also needed direct confirmation.
