## Step 6 Playback Lifecycle and Lifecycle Completion

### Playback Lifecycle

Three consecutive `ossplay -d /dev/dsp0 tone440-s32_1.wav` runs on the final test build all exited 0. Each logged PPLC RUN accepted (`CTL=0x00200002`), followed by accepted `TRIG_STOP`, `DAI_CONFIG HW_FREE`, and `PCM_FREE`. The final host PPLC control was `0x00200000` with RUN clear. The next start succeeded twice, which demonstrates restart for this test sequence, but does not read DSP-private DGCS or prove the firmware channel's precise state.

The PCM STOP/ABORT path clears `running` and calls `callout_stop()` with the associated mutex held. The poll callback drops that mutex around `chn_intr()` and checks `running` again before rescheduling. `callout_stop()` does not wait for an already executing callback; channel destruction uses `callout_drain()`. Therefore STOP is not proven to wait for an in-flight poll and the stop/poll race is not fully resolved. Explicit ABORT/restart stress was not tested.

### Suspend and Resume

No suspend/resume handlers were added and no suspend cycle was run. `sof_dsp_fini()` frees the DMA allocations used directly by sound(4) PCM channel buffers. Calling it while channels remain registered would leave dangling buffer pointers; unregistering PCM instead forcibly shuts down sound(4) channels and requires a defined policy for active streams and mixer state. The capture teardown currently sends `TRIG_RELEASE` after `TRIG_STOP`; the reference treats RELEASE as a resume/start operation, so that teardown also needs correction and validation before it can be reused for suspend.

The existing `sof_dsp_init()` does reload firmware, reset the HDA controller, and recreate topology during normal attach, and codec initialization can configure the detected speaker route. Reusing these operations safely across suspend while preserving or rebuilding channel buffers and error recovery remains unimplemented. Firmware reload, codec restoration and post-resume playback/capture have not been tested.

### Mixer Volume

An experimental hardware master-volume path discovers the codec DAC output amp on the selected speaker route. For the detected ALC255, DAC node `0x02` reports amp capabilities `0x00025757`: 87 gain steps and no advertised mute bit. `mixer vol` is mapped independently per channel to a rounded 0-87 step value, and each set is checked with a codec amp readback. The sound(4) `pcm` control remains software volume; it is not mapped to the DAC amp.

On the final build, requested master levels `30:60`, `60:30`, and `75:75` returned codec readbacks `30:60`, `60:30`, and `75:75` respectively; the level was restored to `75:75`. Codec initialization currently sets route amps to 75% before the mixer initializes, and the mixer framework applies its default levels, so the attach readback is not a preservation of pre-attach hardware state. The framework reports requested mixer levels rather than necessarily exposing hardware step rounding. Because this DAC lacks hardware mute, minimum gain is not guaranteed to be silence.

Audible changes were not independently verified. Hardware mixer completion remains unconfirmed until a listener or reliable acoustic measurement verifies the speaker volume and mute behavior. The existing microphone and record-level controls remain cosmetic.

### Deferred Checks

- Playback position prefers a nonzero, stable 64-bit firmware `host_posn` when the validated stream window is present, and falls back to SD7 LPIB for zero, all-ones or unstable reads. The fallback branch was inspected but not forced in a separate runtime test.
- Capture calls `BUS_DMASYNC_POSTREAD` in `sof_dsp_capture_rawpos()` before the pointer is returned to sound(4). The capture ring geometry is `196608 / 64 = 3072` bytes per block in the observed device state; playback is `48 * 4096 = 196608` bytes.
- `/dev/sndstat` reports `Intel SOF Audio` and `(1p:0v/1r:0v)`. Playback trigger-entry and state snapshots were gated behind `bootverbose`; other successful playback lifecycle diagnostic messages remain ungated and cleanup is incomplete.
- The host stream tag, playback scheduler IDs, topology component IDs, host start ordering and firmware bundle definition were not changed. No DSP-internal DGCS access was attempted.

### Full-Duplex Capture

Concurrent `ossplay` and `ossrecord` both exited 0. The three-second stereo capture contained 288,000 samples with RMS `0.000381`. `/dev/sndstat` continued to report playback and capture.

### Status Summary

- **Playback:** all three S32 runs completed; PPLC RUN latched and STOP/HW_FREE/PCM_FREE acknowledgments were observed. An in-flight poll is not synchronously drained by STOP.
- **Suspend/resume:** not implemented or tested; a safe DMA-buffer and open-channel lifecycle is still needed.
- **Mixer:** experimental DAC master-volume writes passed hardware readback at three levels, but audible verification and hardware mute are not established; PCM volume remains software-controlled.
- **Capture:** concurrent three-second capture RMS was `0.000381` (288,000 samples); `/dev/sndstat` reported playback and capture.