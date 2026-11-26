# Input activity parity

`0001-replay-input-activity.patch` moves the existing CPU/GPU touch-activity
stamp into the shared enqueue path. Explicit `/dev/hakios-touch` replay and
hardware events then exercise the same governor policy. The physical-only
emergency gesture is unchanged. No thermal policy or frequency table changes.

The actual kernel-function regression is `tests/test_input_activity.py`; set
`HAKIOS_INPUT_SOURCE` to test a different source checkout. The isolated XNU
kernel compiles and links. Physical verification is pending USB reconnection;
see `docs/poco-performance-2026-11-13-predictions.md` for the exact device state.
