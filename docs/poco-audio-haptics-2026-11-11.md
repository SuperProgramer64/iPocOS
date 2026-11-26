# Duchamp audio and haptics, 2026-11-11

## Current verified checkpoint: btaudio11

On the radio-on cold boot, without restarting mediaserverd (PID 38), the native Bluetooth plugin
published TECNO-Buds1 as BluetoothA2DPOutput and the shared output context selected it. The route was
queried at uptime 96.107 s, bt_ready=1, battery 38 C. The user confirmed audible operation: “Funciona
perfecto al parecer!” The separate missing-radio boot already verified independent local Speaker audio.
This corrects the startup loading policy; it is not a claim of completed Bluetooth power management.

Preserved image: private/poco-power-usb/userland150/duchamp-full-btaudio11.img, plus SHA256 and
btaudio11-working-manifest.json. Root: root-btaudio11.apfs. Kernel: hakios-kernel.btaudio10. Loader:
duchamp-loader/duchamp_xnu.audio18.bin. Source policy: inject_media.c allows the stock Bluetooth HAL
when com.apple.BTAudioHALPlugin.xpc is registered, independently of radio readiness. Do not restore the
old unconditional veto, radio-readiness veto, or whole-media launch delay.

The headset route was later removed and Speaker was current at uptime 158.37 s; the capture records
that transition but does not establish why. Do not relabel the later Speaker snapshot as failed initial
publication, and do not claim universal reconnect robustness. Native plugin evidence is preserved in
btaudio11-a2dp-evidence.log. All bounded host log readers stopped; the existing 540-second trial/recovery
watchdog remains. The image is saved even after the safe runner removes its temporary package.

## Confirmed hardware and inputs

The device's Android log identifies an AW86927 haptic chip on I2C0 at 0x5a and two AW882xx 2113
(AW88261) speaker amplifiers on I2C6 at 0x34/0x35. The Duchamp DTS maps I2C0 to GPIO137/138,
reset GPIO22, and input enables in IOCFG_BM (0x11d40000). Native haptic GPIO operations use
SET/CLR aliases and restore mux, direction, output and input-enable fields after each transaction.

The firmware was copied read-only from the existing recovery /vendor/firmware directory:

- aw8697_haptic.bin: 5377 bytes, SHA256 768a4ff5b901f9e53fa100389dcb50632fbbb161ca742fdc1fb5602a1ed6f55e.
  Checksum 0x49d8 matches; RAM base 0x0800, 11 waveforms. Android calibrated this motor to trim 0x0e.
- aw882xx_acf.bin: 3440 bytes, SHA256 e2f36517e36dcbb5d23babfbbf4e9ddd9153c281471da32a5c94f4e0c31b46d3.

Reference files and provenance are under private/poco-audio. Public source:
https://github.com/mt6897-devs/android_kernel_device_modules_6.1/tree/lineage-23.2/sound/soc/mediatek/mt6897
and drivers/input/misc/aw_haptic in the same repository.

## Native work preserved

Codex haptic18 programmed and read back all waveform RAM on the real AW86927. Its service then exposed
/dev/hakios-haptic for Darwin actuator samples. The real log is userland150/haptic18-live.log under
private/poco-power-usb. Tests execute the actual C pin-field helpers and I2C code, including rejected writes,
stuck clocks, and restoration of unrelated GPIO fields. The focused suite passed 16 cases.

Claude subsequently implemented drivers/audio/hakios.mtk_audio.c and the MediaTek backend in
hakios.speaker.c. Its later tests corrected the AFE connection to CONN108/109 and signed 24-bit samples
stored in the low 24 bits of 32-bit words. It reduced the amplifier maximum to 12 dB below Android after
a noisy-format test. It also published /product/haptics and reset the MobileGestalt cache, making iOS
recognize the motor. Its log records five taps and a bounded vibration. Preserve these later changes.

The latest tested kernel is private/poco-power-usb/userland150/hakios-kernel.audio, built at 07:11.
Its root staging directory is the Claude session scratchpad root-audio; preserve a durable clone before
that temporary directory is cleaned. The corresponding loader is duchamp-loader/duchamp_xnu.audio18.bin.
The main Apple system and graphics options remain in place.

## Bluetooth HAL investigation

The user reports earbud pairing works; audio output remains under investigation.
Claude found that the original selection/build recipe excludes Apple's HAL plugins. However, audio5's actual
log already shows CoreAudio attempting BTAudioHALPlugin and failing with error 75, twice after mediaserverd
restarts. Do not describe this solely as an absent-file problem.

A usable original plugin was already present at:
private/sysimage-full/rootfs/System/Library/Audio/Plug-Ins/HAL/BTAudioHALPlugin.driver
It occupies approximately 564 KiB; no fresh IPSW extraction was needed.
The unused, interrupted 1,977,614,336-byte scratchpad rootfs.dmg was deleted after checking it had no open
handles and the complete plugin existed. Free space increased from 6.4 to 8.2 GiB.

Trial btaudio6 preserves Claude's audio kernel and root and adds the original plugin to redwood/hal, plus
an on-demand /redwood/bin/halcheck. Only a 35 MiB ramdisk was rebuilt. Existing Apple system storage was
not rewritten. Both boot partitions were checked before the temporary boot_b trial; campaign restoration
uses the established verified backup.

Real halcheck result in btaudio6:
- kern.osproductversion = 16.7.16, kern.osrelease = 22.5.0, kern.osversion = 20H392.
- Both /System/Library/Audio/Plug-Ins/HAL/... and /redwood/hal/... resolve to the 563072-byte executable.
- dlopen(RTLD_NOW|RTLD_LOCAL) succeeds and AudioServerPlugIn_Create exists through both paths.
- halcheck never invokes the factory or starts an audio stream.
- mediaserverd PID 40 remains alive in the first sample. A2DP routing/playback still requires verification.

Logs: private/poco-power-usb/userland150/btaudio6-{halcheck,syslog,connect-syslog,inspect}.*
The bounded observer stops its readers; no continuous host profiling is required.

## Durable artifacts and current limits

The trial image is retained as private/poco-power-usb/userland150/duchamp-full-btaudio6.img with its SHA256
beside it. A cloned durable root is private/poco-audio/stage-btaudio6. Both original and added HAL plugin
paths passed halcheck. The root has no OS_ACTIVITY_DT_MODE or OS_ACTIVITY_ENABLE_DYNAMIC for bluetoothd
or mediaserverd. Driver trace records remain bounded, and host readers have stopped after their requested
capture. Repeated one-shot samples show bluetoothd PID 20, mediaserverd PID 40 and SpringBoard PID 8
unchanged for more than three minutes. Latest measured battery temperature: 30 C.

The reported default route is still Speaker with one device while waiting for an earbud connection.
Successful dlopen alone does not prove CoreAudio factory activation, A2DP route publication, codec streaming,
or audible playback. Those are still pending the live earbud test. General speaker output and haptics
are preserved from Claude's already tested kernel; no new claim of audible Bluetooth output is made.

The temporary phone trial uses nite=540 and the existing campaign restores the verified original boot_b
when recovery returns. Reuse the saved image and established campaign safeguards for follow-up trials.

## Follow-up: actual media-process veto

The user reports btaudio6 still has no Bluetooth audio. btaudio7 added CFBundle and HAL-registry probes.
The registry probe initially constructed CFBundle through the redwood alias before CoreAudio enumerated
the System alias, causing duplicate factory UUID errors inside that diagnostic process. That artifact is
corrected by querying HAL first and using the canonical System bundle path. It must not be interpreted as
a spontaneous error in mediaserverd.

The concrete media-process blocker is userland/src/inject_media.c, hakios_media_dlopen. Trial 104 had added
an unconditional BTAudioHALPlugin refusal to suppress XPC retries on devices without Bluetooth. The exact
refusal string is present in the injected libhakios.media.dylib retained in all preceding audio roots.
This explains why standalone halcheck dlopen succeeded but the media daemon could not load the same file.

btaudio8 rebuilds libhakios.media.dylib with the veto conditional on a successful, correctly sized
kern.hakios.bt_ready == 1 query. Other media hooks remain. The policy reads hardware state only at load time;
there is no background poll. A regression test compiles the actual wrapper from inject_media.c and loads
an actual temporary dylib; it fails before the correction and passes afterward. It also verifies absent,
truncated and invalid readiness reports remain blocked and unrelated libraries still load.

Native compilation succeeded with one existing camera_device.c deprecation warning for CVBufferGetAttachment.
Real-device verification of plugin registration, A2DP route publication, and audible playback is pending.
Two abandoned Claude kernel-log readers (audio4 and audio5) were terminated before follow-up captures.

## Audible A2DP verified; cold-start dependency

In btaudio8, restarting ONLY mediaserverd after the native controller was ready changed the outcome:
mediaserverd PID 195 registered its audio-plugin connection with bluetoothd, published TECNO A2DP,
returned StartIO 0, and encoded AAC at 221 kbps. The user explicitly confirmed audible Bluetooth playback.
Volume-change notifications also crossed the native path. The restorable image is
private/poco-power-usb/userland150/duchamp-full-btaudio8.img, with SHA256 beside it.

The remaining issue is startup ordering: an early CoreAudio load attempt can cache the refusal before
native Bluetooth is ready. A whole-media-daemon wait was prepared but was not installed; it is superseded
by native CoreAudio loading conditions so local audio does not wait for Bluetooth.

## Event-driven Bluetooth-only dependency (btaudio10)

The original media job starts directly, without a launcher, delay or dependency on a radio. The injected
media compatibility layer provides a process-local metadata view ONLY for com.apple.audio.BTAudioHALPlugin.
It supplies the standard AudioServerPlugIn_LoadingConditions / IOService Matching dictionary. The requested
service is IOService named bluetooth with hakios-native-hci-ready == true. All other bundle metadata and
all other plugins retain their original behavior. Apple's on-disk bundle and full system image are unchanged.

The native driver publishes its address in IODeviceTree for bluetoothd, but now waits until H4 control
registration and device-node creation both succeed before publishing the service for IOKit matching.
CoreAudio can defer only this plugin and load it on service arrival; no runtime polling is required.
A failed control/device registration also clears bt_control after deregistration, preventing a stale pointer
from being reported as a ready controller. Early firmware or ownership failures never publish a ready service.

Tests use real CoreFoundation bundles to verify that only Bluetooth gains the IOService condition, original
metadata stays unchanged, and the speaker bundle has no dependency. The actual dlopen wrapper still checks
a correctly sized native readiness report. Its regression exercises a real dylib, including absent or
truncated readiness and unrelated-library loads. Both tests pass; kernel and injected library compile.
Native real-device cold-start and missing-radio verification remain pending at this checkpoint.

Known transport limits retained: full BGFSYS sleep/power-cycle recovery is not reliable, so sessions retain
MCU ownership and use HCI reset on close. This avoids the measured failed wake path; low-power behavior and
long-duration reconnect are not claimed complete. Readiness alone never proves A2DP playback.

## btaudio10 result and final service-level guard

The missing-radio boot (mtkbt=0) passed: bt_ready=0, Speaker was published, AudioQueueStart returned 0,
24000/24000 tone frames were accepted, the native amplifier path reported zero dropped frames, and haptic
waveforms initialized. The original media job ran directly, without a Bluetooth-dependent launcher.

On the normal cold boot, Bluetooth published both TECNO SCO and A2DP devices, but CoreAudio did not publish
the audio route. Restarting only mediaserverd after device arrival immediately produced BluetoothA2DPOutput.
Thus the IOKit loading condition matched an already-present device, but did not activate the deferred plug-in
on late arrival in this runtime. It is not shipped as the final loading policy.

btaudio11 removes those process-local metadata hooks and changes the old dlopen guard to require the actual
registered com.apple.BTAudioHALPlugin.xpc service, rather than a powered/initialized radio. This is the real
software dependency: the stock plugin can connect asynchronously while the controller is initializing or
off, and receive devices later. When no provider job is registered, the legacy busy-retry configuration
remains blocked. Every acquired bootstrap send right is released. Local audio and decoding start normally.

The revised regression compiles the actual loader wrapper, loads real temporary dylibs, and supplies a real
Mach endpoint through a controlled bootstrap lookup. It checks radio-independent service loading, failed or
empty lookup rejection, unrelated libraries, and balanced send-right references. Four focused tests passed
at the native media build checkpoint. The missing-radio and normal-boot device tests remain pending for 11.

The kernel's delayed ready-service publication and stale-control-pointer cleanup remain as truthful status
and failure-handling improvements. BGFSYS sleep/power-cycle recovery remains an explicitly unresolved limit;
retained MCU ownership avoids the measured broken wake path. Do not claim full power management or universal
reconnect robustness merely from successful A2DP playback.

## Heat report and controlled end of btaudio11off (12:21 Caracas)

The user reported a dead-looking iOS UI and a warm phone. Collection had already completed and the
observer issued /redwood/bin/endrun. Its host call timed out during disconnect, but pstore confirms
`mtkkeys: the host asked the run to end (kern.hakios.end_run)`. The campaign returned to OrangeFox
and restored the original boot_b with verified checksum. No new phone trial is scheduled after this report.
This establishes why this run ended; it does not disprove a user-visible stall before that request.

This missing-radio trial passed local audio: bt_ready=0, Speaker route, AudioQueueStart 0, all 24000
frames accepted, and zero audio XPC interruptions in the captured window. Over two process snapshots
5.109 seconds apart, mediaserverd used 0.94% of one core, launchd 0.29%, SpringBoard 3.99%, backboardd
18.73%, kernel_task 21.33%, diagnosticd 9.51%, and usbmuxd_dev 5.77%. This does not show the previous
media XPC busy loop; a short sample does not establish the source of all heat. Host-requested live
syslog was active during the measurement, so diagnostic/USB cost must not be called idle baseline.

Battery temperature was 39.7–39.9 C in syslog (integer sysctl rounded to 40 C); GPU firmware reported
54 C. Recovery battery readings then decreased from 39.1 to 38.5 C while charging. The normal radio-on
cold-start A2DP test remains pending; do not label btaudio11 as a verified Bluetooth audio fix yet.
Full CPU/sample evidence: private/poco-power-usb/userland150/btaudio11off-heat-review.json.
Collected pstore: private/phone-logs/20261111-121930. No stress run or thermal bypass was launched.
