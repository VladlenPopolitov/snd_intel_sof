# Step 9 PCI Suspend and Resume

## Implementation

- PCI `device_suspend` closes the PCM gate, waits for in-flight trigger, position and mixer operations, stops both channel callouts and drains them outside the device mutex. Channel references are retained until the drains complete; STOP/ABORT during suspension clears the saved running state.
- The DSP suspend path stops playback and cyclic capture, zeroes the playback audio ring after stopping playback, stops codec CORB/RIRB, and stalls/resets the DSP. The capture and playback DMA allocations and their sound(4) buffer bindings are retained.
- Resume boots the retained firmware payload, resets the HDA controller, recreates topology and starts cyclic capture, then reinitializes and probes the codec and reapplies saved master volume, including speaker pin mute. PCM polling is restarted for channels that remained active across the transition. A resume failure leaves the PCM gate closed; errors are logged.
- HDA interrupts are masked while the PCM gate is closed and re-enabled on successful PCM resume. The interrupt handler checks the suspend gate before accessing HDA registers.
- The stream tags, topology component/scheduler IDs, link preparation ordering, and existing speaker pin mute code were not changed.

## Verification

- `make clean && make` passed without compiler warnings; bmake emitted its existing object-directory warning. An incremental rebuild after the final codec restoration guard also passed.
- The module reloaded and `/dev/sndstat` reported `Intel SOF Audio` with playback and capture. Concurrent three-second `ossplay` and `ossrecord` both exited 0 after reload.
- Idle `devctl suspend pcm0` / `devctl resume pcm0` exercised the device hooks without suspending the whole machine. Firmware reported `FW_READY`, capture topology was recreated, and the ALC255 speaker path was configured. Concurrent playback and capture after resume exited 0; a final three-second capture contained 288,000 samples with RMS `0.000640`.
- A device-only cycle with master volume at zero restored the speaker pin mute readbacks as `0x80` on both channels. After the final build's device-only cycle, mute/unmute again read back `0x80`/`0x00`; master volume was restored to 75%.
- A device-only cycle was also performed while playback and capture had `/dev/dsp0` open. Both processes exited 0, the 20-second capture contained 1,920,000 samples with RMS `0.000925`, and the log showed firmware ready, codec setup, and playback PPLC RUN accepted. This active-stream test preceded the final guard that checks whether an existing hardware master control was rediscovered.
- The first device-only resume exposed a bug: `sof_hda_codec_probe()` returns a codec count, and a count of one was initially treated as an error. It was corrected to accept a positive count; subsequent device-only cycles passed. `devctl resume` itself returned success even on that first failure, so driver logs and functional checks are necessary.
- No lock-order, panic or deadlock warning appeared in the inspected recent kernel log. The queried WITNESS sysctls were unavailable, so WITNESS coverage is not established.

## Limitations

No whole-system suspend/sleep and wake cycle was performed. Device-only cycles do not test PCI power loss, platform sleep ordering, IOMMU restoration, or system wake behavior. Active-stream audio continuity and audible output quality across suspend were not measured; a ring reset may produce a discontinuity. Error recovery after failed codec teardown or firmware boot may leave PCM quiesced and requires further testing. More STOP/ABORT, concurrent mixer and suspend stress testing is needed before treating the lifecycle as fully validated.