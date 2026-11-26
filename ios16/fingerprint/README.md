# In-display fingerprint research

The panel and FPC sensor patches preserve the development sequence from illumination and interrupt experiments to the sensor provider. Some apply to intermediate HakiOS source snapshots. The XNU hardware patch contains the sensor baseline for further work.

In `fod20`, `mitee_focd` established a session with the sensor service and connected to the Mesa bridge. The interface stopped at the Apple logo while SpringBoard was waiting on BiometricKit. `launchd` recorded 33 consecutive `biometrickitd` crashes with `SIGSEGV`, which also reproduced in an isolated run. With the experimental Mesa service unloaded, the system reached the passcode keypad and accepted the passcode, then the UI stalled.

Outstanding work includes the cause of the BiometricKit crash, reliable transition to SpringBoard, a full physical enrollment, match-based unlock, and enrollment persistence after reboot.
