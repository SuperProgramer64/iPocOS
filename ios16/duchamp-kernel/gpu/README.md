# POCO X6 Pro: Mali-G615 GPU work

The physical GPU now executes command streams, a PanVK compute fill, and a
vertex/tiler/fragment triangle. This does **not** yet mean SpringBoard uses
hardware-accelerated Metal. The standalone Metal bridge now passes its buffer, shared-texture, IOSurface
and no-copy memory tests after correcting write-only mappings. Metal shader
draws and compositor integration remain to be verified.

The current evidence and integration boundary are recorded in:

- `docs/gpu-g615-2026-11-07.md`: firmware, physical CSF execution and PanVK results.
- `docs/gpu-metal-followup-2026-11-07.md`: review of Claude's last work, failed
  Metal texture allocation, and the write-only mapping correction.
- Earlier `docs/gpu-csf-bootstrap-2026-11-07.md` and
  `docs/gpu-panthor-transport-2026-11-07.md`: historical bootstrap phases.

## Patch history

1. `0001-gpueb-validate-replies.patch`: validate actual RX slots 56–61.
2. `0002-csf-memory-setup.patch`: translation, cache attributes and exclusions.
3. `0003-csf-physical-firmware.patch`: load firmware and validate its runtime.
4. `0004-csf-mcu-page-permissions.patch`: preserve the measured access fix.
5. `0005-csf-global-config-ping.patch`: configure and verify a fresh PING ACK.
6. `0006-panthor-query-buffer-transport.patch`: initial IOKit/libdrm transport.
7. `0007-csf-vm-sync-command-submission.patch`: initial VM, fences and command
   submission implementation, subsequently extended and corrected by Claude.
8. `0008-metal-test-preserve-stderr.patch`: preserve the diagnostic logger's
   pipe instead of hiding Mesa's mapping error in `m2v_test`.

These patches record successive development stages; later source changes and
Claude's latest export supersede the initial implementations. Do not apply this
historical series over the current shared tree or replace the current complete
phone image with an old bring-up candidate. The active Darwin transport source
is `duchamp-userland/panthor-drm/panthor.drm.c` in the POCO workspace.

Firmware startup, PING and a device name are insufficient acceleration tests.
Require executed GPU work and verified output pixels; require compositor draws
separately before claiming an accelerated desktop. QEMU does not execute G615
firmware or shaders. The host IOKit benchmark also mocks GPU submissions.

Private firmware, Apple binaries, phone images and captured logs are not part
of this public patch bundle.
