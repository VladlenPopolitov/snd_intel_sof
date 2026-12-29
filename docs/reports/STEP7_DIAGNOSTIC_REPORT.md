# Step 7 Lifecycle and Speaker Mute Diagnostic Report

## Capture Teardown and Polls

- Capture teardown now sends `TRIG_STOP`, then `PCM_FREE`, then stops SD0. It no longer sends `TRIG_RELEASE`. On an idle module reload, the new driver logged `capture PCM_FREE accepted`; errors from either IPC are logged.
- Playback and capture poll callbacks save a per-channel generation before releasing `sc->mtx` for `chn_intr()`. STOP/ABORT increments the generation while clearing `running`; a callback from an older generation cannot reschedule or perform the post-notification playback DMA sync after a stop/restart.
- This is not a synchronous poll drain. A callback already inside or waiting to enter `chn_intr()` can still be in flight after STOP. Channel free still uses `callout_drain()`. Stress testing explicit STOP/ABORT and rapid restart remains outstanding.
- `sc->play_streaming` is not cleared before `sof_dsp_playback_stop()`: the existing DSP stop helper uses that flag to decide whether to send `TRIG_STOP`. Clearing it earlier would suppress the firmware stop IPC.

## Speaker Pin Mute

The selected speaker widget's output-amp capabilities are queried at route discovery. If the amp advertises mute, setting master volume to zero sets bit `0x80` in the speaker pin amp, and nonzero clears it. Stereo pins are handled independently; for a mono pin, the shared amp is muted only when both requested channels are zero. Existing pin gain bits are retained, and each set is checked by a GET_AMP_GAIN_MUTE readback.

The detected ALC255 speaker pin was `0x14`, with DAC `0x02`. On the clean test build, master volume levels 25%, 90%, 0%, and restored 75% produced DAC readbacks 25:25, 90:90, 0:0, and 75:75. Both speaker pin channels read `0x80` at zero and `0x00` at nonzero. Asymmetric requests 0:75 and 75:0 read `0x80/0x00` and `0x00/0x80` respectively, followed by `0x00/0x00` at 75:75. This FreeBSD `mixer` uses normalized values: `vol=0.25`, not `vol=25`; the latter clamps to 100%. Audible mute and volume changes were not independently verified.

## Suspend and Resume

**Not implemented or tested.** No PCI suspend/resume handlers or DSP suspend/resume APIs were added, and no system suspend cycle was attempted. Keeping the DMA allocations is necessary but insufficient: PCM callouts and `chn_intr()` may be in flight, open sound(4) channels retain state, and mixer callbacks may race codec ring destruction or reinitialization. A safe implementation needs a synchronized suspend gate, channel and mixer quiescence, in-flight callback draining without sound(4) lock inversion, state restoration, and failure handling before firmware/topology/codec reinitialization can be enabled. The generation guard alone does not provide those guarantees.

## Build and Verification

- `make clean && make` passed. The driver reloaded and `/dev/sndstat` reported `Intel SOF Audio` with playback and capture.
- Concurrent `ossplay -d /dev/dsp0 tone440-s32_1.wav` and three-second `ossrecord` both exited 0. Capture contained 288,000 samples with RMS `0.000297`.
- Recent kernel messages inspected after the tests showed no lock-order, WITNESS, panic, deadlock, or capture teardown error. This is not a proof of race freedom.
- The host and link stream tags, topology component assignments, PPLC preparation ordering, and SD7 RUN -> TRIG_START -> PPLC RUN sequence were not changed. No DSP-internal DGCS write was added.

## Remaining Work

Implement and test safe PCI suspend/resume, including active/open PCM and mixer handling and preserved DMA buffers; perform a real suspend/resume cycle and verify playback, capture, and restored volume. Validate STOP/ABORT under concurrent polling and rapid restart, and obtain audible or acoustic speaker-mute confirmation.