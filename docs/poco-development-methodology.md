# HakiOS Duchamp development methodology

## Establish ownership and preserve a verified checkpoint

Read the current progress handoff and exact artifact manifest first. Check running campaigns, builds,
automatic installers and host USB readers. A recovery device being present does not authorize overlapping
writes. Use the established campaign lock and verified boot backup. Preserve unrelated dirty source files.
Record source hashes, loader arguments, kernel, RAM root, plugin and target serial for every trial.

The last audible Bluetooth checkpoint is btaudio11. New graphics/input/microphone changes must preserve
its media guard, native MediaTek speaker format/routing, gain cap, haptic firmware, Wi-Fi and Bluetooth jobs.

## Use the smallest actual artifact boundary

A source change needs its real consumer rebuilt. Kernel driver: synchronize source into the assembled
XNU tree, then build. Metal frontend: rebuild frontend.o and relink the Metal plugin. Rust runtime:
rebuild the bridge, then relink. Launch job, dylib or HAL bundle: update the RAM-root staging tree.
Repackage that small root and the temporary boot image; do not claim recompilation from an unchanged
artifact. Do not create a new full Apple system image or mount APFS just to copy an already available
564-KiB HAL bundle. Use read-only extraction of only a genuinely missing input when necessary.

## Prove which component fails

For a report of corruption, retain the user's actual image/video and an on-device screenshot. Record
host time and phone uptime separately; the loader's fixed epoch makes syslog dates misleading.
Collect bounded kernel log, bounded syslog, real sensor/frequency samples, process IDs and CPU deltas.
A panic-free kernel is not evidence of correct rendering. A screenshot without a visible defect does
not refute a transient defect in a different frame. Keep all causes labelled observed or hypothesized.

For resource pressure, record owning PID, private/imported bytes, live/closed-but-mapped BO counts,
map/refcount state, inflight queues and cache retained bytes. Do not raise budgets to hide a leak.
Trace allocation through frontend, Vulkan object, PanVK BO, VM mapping, completion and final release.
Distinguish optional cache ownership from active texture and in-flight command ownership. Evicting an
optional cache reference must never unmap memory still used by GPU work.

For coherency, reproduce separately with controlled CPU-to-GPU writes, GPU-to-CPU reads, views/aliases,
reused video buffers, multiple planes, lock/unlock flags, fences and actual completion. A producer seed
is not a substitute for ownership or completion. A diagnostic run may change one relevant cache option,
but do not call that a verified root cause without before/after reproduction and counters.

## Validate before installing

Write a regression that exercises the failing ownership or hardware-independent C/C++ policy. Observe
its original failure, apply the targeted correction, then rerun. Use real ARC/CF ownership for lifetime
logic, actual driver helpers for bounds/register fields, and controlled MMIO only where hardware cannot
run on the host. Host tests and QEMU do not prove physical Mali firmware, display, DMA or audio behavior.
Run relevant checks and the full suite when source changes justify it; record known failures by name.
Never label a red suite green or conflate a test harness compilation failure with a physical GPU fault.

## Physical trial and collection

Use one safe campaign, only its verified target partition, original boot backup, measured loader args,
working recovery and preserved amplifier/thermal guards. State the test timer and any manual stop clearly
before the user reproduces a failure. Do not introduce arbitrary thermal cutoffs that interrupt the
agreed reproduction; actual thermal shutdowns/protections remain enabled. Do not disable guards to
chase performance. If a real safety stop is necessary, save the latest state and report exactly why.

Capture short baseline and workload windows; record instrumentation state. Full syslog relay consumes
resources and can alter the measurement. Named one-shot counters and on-demand snapshots are preferable
outside investigation. Close host log readers after the bounded capture. A persistent USB command
service is not permission to leave a profiling loop or synthetic UI tour running forever.

Test local audio with Bluetooth unavailable and normal cold boot, then headset connect, playback,
disconnect back to Speaker and reconnect. Do not restart mediaserverd to conceal a startup bug. For a
microphone, verify real nonzero captured samples, clipping/DC/noise, rate/channel correctness and iOS
recording before declaring the existing HAL's device name functional.

For video graphics stability, use the same source/resolution and check allocation slope and pixel
correctness across playback, pause, fullscreen, app switch, lock/unlock and return to the home screen.
Measure frame timing and CPU/GPU load after warmup; include p95/p99 and missed frames, not just panel Hz.
Maintain original wallpaper/blur and native iOS controls unless the user explicitly accepts a fallback.

## Report and handoff

Separate code built, host tests passed, hardware counters observed and user-confirmed behavior. Save
known-working artifacts and hashes before the runner deletes its temporary package. Append exact failures,
reproduction and outstanding limits to the handoff. An expected end_run panic is a controlled exit; do
not describe it as a mysterious crash. Do not report a root cause solely because a plausible knob exists.
