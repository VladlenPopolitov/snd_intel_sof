# Step 5 Playback Diagnostic Report

## Summary

A timestamped 440 Hz playback experiment was performed once after unloading/reloading the SOF module. The tone was generated as 48 kHz stereo S32 and written with SoX to `/dev/dsp0`. The command failed with `Invalid argument` after 74% and the driver reported `chn_write(): dsp0.virtual_play.0: play interrupt timeout, channel dead`.

Normal playback configuration was preserved: 192 KiB ring, 48 × 4096-byte periods, host S32, link/codec 24-bit.

## Wakeup Path Inspection

- `sof_intr()` only handles HDA interrupt status and the SD0 capture stream status. It does not call `chn_intr()` for the playback channel.
- `sof_pcm_play_poll()` is configured in `sof_chan_trigger()` for playback and calls `chn_intr()` on the playback channel every 5 ms at the 200 Hz poll cadence.
- Therefore, playback wakeups are expected to come from the playback poll callout, not from `sof_intr()` handling SD7.
- The timestamped poll observed repeated `chn_intr()` calls, confirming the playback wakeup callback was running.

## Single Timestamped Attempt

External experiment timestamps:

- Unix timestamp: `1798363686`
- Terminal uptime: `12:28:06`
- Tone write end: `12:28:16`

Relevant kernel log excerpt:

```text
pcm0: t=81455 pcm playback chn_intr call LPIB=68640 DPIB=69024 SD_CTL=0x20140002 SD_STS=0x20
pcm0: t=81455 pcm playback chn_intr call LPIB=68640 DPIB=69024 SD_CTL=0x20140002 SD_STS=0x20
...
pcm0: chn_write(): dsp0.virtual_play.0: play interrupt timeout, channel dead
pcm0: playback stopped: SD7 CTL=0x00040000 link CTL=0x00000000 PPCTL=0x40000081
```

The timestamped polling lines were repeated at `time_uptime=81455` with unchanged values:

- LPIB: `68640`
- DPIB: `69024`
- SD_CTL: `0x20140002` (`RUN` set)
- SD_STS: `0x20` (no FIFO/descriptor error bits observed)

The trigger-entry/start-return logs and host_posn snapshot were not captured in this run. Host_posn therefore cannot be used to answer the DMA question from this experiment.

## DMA Advance Finding

The observed SD7 LPIB/DPIB values did not change across the captured timestamped polling lines, while the playback wakeup callback continued calling `chn_intr()`. Based on the available timestamped evidence, the DMA appears stalled at LPIB `68640`/DPIB `69024` in this attempt.

This does not prove why the DMA stalled and does not establish a missing wakeup path, because host_posn and an advancing link LLP were not captured. The result is consistent with a firmware/link/DMA start issue or a PCM ring timing issue, but is not sufficient to select either one.

## Tone and Result

- Sound: 440 Hz sine, 48 kHz, 32-bit signed stereo, 3 seconds.
- Expected: a clean 440 Hz tone.
- Observed: SoX reached 74% and failed at `/dev/dsp0` with `Invalid argument`.
- No clean 440 Hz tone was confirmed.

## Capture and Device State

- Capture RMS after the attempt: `0.000300`.
- `/dev/sndstat`: `(play/rec)`.
- Stopped state: SD7 CTL `0x00040000`, link CTL `0x00000000`, PPCTL `0x40000081`.

## Second Timestamped Experiment: LLP and host_posn

External experiment timestamps:

- Unix timestamp: `1798364392`
- Terminal uptime: `12:39:52`
- Tone write end: `12:40:02`

The playback poll logged five correlated positions on the single 440 Hz attempt:

```text
pcm0: t=82161 pcm playback chn_intr call LPIB=68640 DPIB=69024 LLP=212992 host_posn=66816 SD_CTL=0x20140002 SD_STS=0x20
```

This repeated timestamped value remained unchanged across the captured poll lines:

- LPIB: `68640`
- DPIB: `69024`
- Link LLP: `212992`
- Host stream `host_posn`: `66816`
- SD_CTL: `0x20140002` (`RUN` set)
- SD_STS: `0x20`

Failure confirmation:

```text
pcm0: chn_write(): dsp0.virtual_play.0: play interrupt timeout, channel dead
pcm0: playback stopped: SD7 CTL=0x00040000 link CTL=0x00000000 PPCTL=0x40000081
```

## Stall Location Finding

The timestamped polling did not observe advancement in LPIB, DPIB, link LLP, or host_posn during the playback wait. All four values remained fixed. No FIFO or descriptor error bits were observed in SD_STS (`0x20`).

This data establishes that the stall is not limited to one separate host/link observation; all measured DMA and DSP position values remained pinned. It does not by itself identify whether the freeze originates in host DMA setup, DSP pipeline consumption, or link DMA setup, because no earlier-to-later advancing sample was captured. The result is consistent with the whole playback chain becoming stopped or blocked shortly after start.

## Second Attempt Tone and Result

- Sound: 440 Hz sine, 48 kHz, 32-bit signed stereo, 3 seconds.
- Expected: a clean 440 Hz tone.
- Observed: SoX reached 74% and failed at `/dev/dsp0` with `Invalid argument`.
- No clean 440 Hz tone was confirmed.

## Capture and Device State After the Second Attempt

- Capture RMS: `0.000290`.
- `/dev/sndstat`: `(play/rec)`.


## C-State and SD7 Interrupt Acknowledgment Experiment

### C-State Result

- Original `hw.acpi.cpu.cx_lowest`: `C1`
- Original `dev.cpu.0.cx_lowest`: `C1`
- Supported values: `C1`, `C2`, `C3`
- Explicit C1 readback: `hw.acpi.cpu.cx_lowest=C1`, `dev.cpu.0.cx_lowest=C1`

C1 was already the active baseline. Setting C1 again produced no C-state change.

The clean 440 Hz attempt under C1 reached 74% and failed with `Invalid argument`. Timestamped values remained pinned:

```text
LPIB=68640 DPIB=69024 LLP=212992 host_posn=66816 SD_CTL=0x20140002 SD_STS=0x20
```

The C1 pin did not make LPIB, DPIB, LLP, or host_posn advance further. It stalled at the same values observed in the prior attempt.

### `sof_intr()` SD7 Path

`sof_intr()` does the following:

1. Reads and acknowledges global `SOF_HDA_INTSTS`.
2. Checks global stream status bit 0.
3. Reads only `SOF_HDA_SD0_BASE + SOF_HDA_SD_STS`.
4. Clears only SD0 status bits.

It does not read or clear SD7 `BAR0 + 0x160 + 0x03`. It does not distinguish or process SD7 completion status separately. The playback callout calls `chn_intr()` for the PCM channel, but this is independent of HDA interrupt status acknowledgment.

No “first HDA interrupt status” line was observed in the C1 playback run. This does not by itself prove that no interrupt fired, because interrupt logging is conditional on the first status read and existing dmesg had no first-SD7-specific line. No SD7-status acknowledgment log exists in the source.

### C1 Attempt Result

- Sound: 440 Hz sine, 48 kHz, S32 stereo, 3 seconds.
- Expected: clean tone for 3 seconds.
- Result: SoX reached 74%, then returned `Invalid argument`; driver reported `chn_write(): dsp0.virtual_play.0: play interrupt timeout, channel dead`.
- SD7 stopped on stop: `SD7 CTL=0x00040000`, link CTL `0x00000000`, PPCTL `0x40000081`.
- Capture RMS after the attempt: `0.000515`.
- `/dev/sndstat`: `(play/rec)`.


## SD7 Interrupt Acknowledgment Fix Attempt

### Code Changes

- SD7 SD_CTL now includes RUN, IOCE, FEIE, and DEIE.
- `sof_intr()` acknowledges global `SOF_HDA_INTSTS` and clears both SD0 and SD7 stream status where status bits are set.
- Capture SD0 handling remains in place and unchanged in function apart from the additional SD7 block.
- Global INTCTL enables SD0 bit 0 and SD7 bit 7 alongside GIE.

### Playback Result

With the fix installed:

- SD7 SD_CTL read `0x2014001e` during playback (`RUN|IOCE|FEIE|DEIE`).
- SD_STS remained `0x20` and no FIFO/descriptor error bits appeared.
- LPIB, DPIB, LLP, and host_posn remained pinned at `68640`, `69024`, `212992`, and `66816`.
- The 440 Hz tone did not complete: SoX reached 74% and returned `Invalid argument`.
- The driver reported `chn_write(): dsp0.virtual_play.0: play interrupt timeout, channel dead`.
- No `first HDA interrupt status` or SD7-specific interrupt log appeared after this attempt.
- Capture RMS after the attempt: `0.000298`.
- `/dev/sndstat`: `(play/rec)`.

The SD7 interrupt enable/status-acknowledgment change did not advance the stalled DMA positions or complete the 440 Hz playback attempt.


## DSP Trace Window Capture

A stalled 440 Hz attempt was run, and the module remained loaded while the BAR4 trace window at `0xe0000` was dumped for `0xe0000–0xe03ff` (64 × 16-byte entries).

SoX result: reached 74%, failed with `Invalid argument`; no playback stream state text was identified in the trace window.

### Raw Trace Entries (First 16 Rows)

```text
win3[0x0]: 1fffa8d0 00ffffff 24809d78 00000000
win3[0x10]: 20011634 1fffa8d0 00ffffff 24813382
win3[0x20]: 00000000 20011634 1fffa8d0 00ffffff
win3[0x30]: 2481c979 00000000 20011634 1fffa8d0
win3[0x40]: 00ffffff 24825f8a 00000000 20011634
win3[0x50]: 1fffa8d0 00ffffff 2482f578 00000000
win3[0x60]: 20011634 1fffa8d0 00ffffff 24838b83
win3[0x70]: 00000000 20011634 1fffa8d0 00ffffff
win3[0x80]: 2484217a 00000000 20011634 1fffa8d0
win3[0x90]: 00ffffff 2484b7f8 00000000 20011634
win3[0xa0]: 1fffa8d0 00ffffff 24854d7c 00000000
win3[0xb0]: 20011634 1fffa8d0 00ffffff 2485e380
win3[0xc0]: 00000000 20011634 1fffa8d0 00ffffff
win3[0xd0]: 2486797d 00000000 20011634 1fffa8d0
win3[0xe0]: 00ffffff 24870f88 00000000 20011634
win3[0xf0]: 1fffa8d0 00ffffff 2487a576 00000000
```

### Decoding Result

No Tiger Lake `.ldc` file or installed trace decoder was found locally. The window contained 64 non-zero 16-byte rows with no readable ASCII trace strings. The entries alternate around `1fffa8d0`, `20011634`, `00ffffff`, and timestamps such as `24809d78`, but no textual component or pipeline error could be resolved without `.ldc` debug symbols.

### Playback Connectivity

The topology parser instantiated the full playback path:

```text
PCM0P -> BUF30.0 -> PGA30.0 -> BUF30.1 -> MIXER1.0
       -> BUF1.0 -> PGA1.0 -> BUF1.1 -> HDA0.OUT
```

Component IDs:

- PCM0P: 100
- BUF30.0: 101
- PGA30.0: 102
- BUF30.1: 103
- MIXER1.0: 104
- BUF1.0: 105
- PGA1.0: 106
- BUF1.1: 107
- HDA0.OUT: 108

The topology graph supplied the route edges and `PIPE_COMPLETE` was accepted for pipelines 30 and 1. No missing playback widget or missing `COMP_CONNECT` edge was reported. The trace window did not identify a mixer, buffer, PGA, or HDA component error.


## MIXER1.0 and Cross-Pipeline COMP_CONNECT Investigation

### MIXER1.0 COMP_NEW

The logged component creation fields were:

- Comp ID: `104`
- Sink periods: `2`
- Source periods: `2`
- Frame format: `SOF_IPC_FRAME_S32_LE` (`2`)
- XRUN action: `SOF_XRUN_STOP` (`1`)

No post-COMP_NEW topology or control IPC was sent to MIXER1.0. The local `vendor/ipc/control.h` defines generic control structures, but this driver sends no `COMP_CTRL` or mixer-routing control command after component creation. No safe mixer-input unmute fix was applied because no established mixer control command was present in the local topology implementation.

### Playback COMP_CONNECT Edges

Every playback edge was sent and accepted in order:

```text
100 -> 101  PCM0P -> BUF30.0
101 -> 102  BUF30.0 -> PGA30.0
102 -> 103  PGA30.0 -> BUF30.1
103 -> 104  BUF30.1 -> MIXER1.0
104 -> 105  MIXER1.0 -> BUF1.0
105 -> 106  BUF1.0 -> PGA1.0
106 -> 107  PGA1.0 -> BUF1.1
107 -> 108  BUF1.1 -> HDA0.OUT
```

Both cross-pipeline edges were present:

- `BUF30.1 (103) -> MIXER1.0 (104)`
- `MIXER1.0 (104) -> BUF1.0 (105)`

No edge returned an IPC error. `PIPE_COMPLETE` was accepted for pipelines 30 and 1.

### 440 Hz Retest

The known 440 Hz tone was the only playback used for this retest.

- Result: failed at 74% with `Invalid argument`.
- The driver reported `chn_write(): dsp0.virtual_play.0: play interrupt timeout, channel dead`.
- Timestamped positions remained pinned:
  - LPIB `68640`
  - DPIB `69024`
  - LLP `212992`
  - host_posn `66816`
  - SD_CTL `0x2014001e`
  - SD_STS `0x20`
- Capture RMS after the retest: `0.000370`.
- `/dev/sndstat`: `(play/rec)`.

The mixer edge diagnostic found no missing COMP_CONNECT edge and no post-CREATE mixer-unmute IPC. The retest did not change the stall or produce a clean 440 Hz tone.


## Playback PGA and Mixer Control Investigation

### Topology Control Declarations

The topology parser found:

- `MIXER1.0`: `num_kcontrols=0`; no mixer switch/volume/enum control.
- `PGA30.0`: `num_kcontrols=1`; control name `30 Playback Volume`.
- `PGA1.0`: `num_kcontrols=1`; control name `1 Master Playback Volume`.

No `SND_SOC_TPLG_TYPE_MIXER` control section was found for MIXER1.0. The PGAs declare ALSA volume-style controls, but the exact topology control index was not recovered safely from the bounded binary parser.

### PGA Control IPC Test

A temporary IPC3 volume GET/SET test used:

- Command: `SOF_IPC_GLB_COMP_MSG | SOF_IPC_COMP_GET_VALUE` / `SET_VALUE`
- Command code: `0x60070000` after the global/component command combination
- Component IDs: 102 (PGA30.0) and 106 (PGA1.0)
- Volume command: `SOF_CTRL_CMD_VOLUME`
- Channel type: value-channel GET/SET
- Set value: `65536` (unity) for channels 0 and 1
- Control index: 0

The firmware returned:

```text
pcm0: IPC3 cmd=0x60070000 rejected by DSP: reply_cmd=0x10000000 err=-22
```

This is an `EINVAL`/unsupported control IPC result. No GET_VALUE state was returned, and no SET_VALUE reply was accepted. The temporary helper was removed after the test. A later exact-packet retry was prepared locally, but source cleanup restored the normal topology before a valid firmware GET/SET response was observed.

### 440 Hz Retest

The 440 Hz 48 kHz S32 stereo tone reached 74% and failed with `Invalid argument`; it did not complete as a clean 440 Hz tone. Timestamped positions remained pinned:

- LPIB `68640`
- DPIB `69024`
- Link LLP `212992`
- host_posn `66816`
- SD_CTL `0x2014001e`
- SD_STS `0x20`

Capture RMS after the control retest: `0.000383`.

MIXER1.0 itself has no topology control. The playback PGAs have volume controls, but the firmware rejected the attempted component control IPC. The control IPC test did not resolve the stall.


## PGA1.0 Exact Control Packet Investigation

The local upstream IPC3 source confirms that `SOF_IPC_COMP_GET_VALUE`/`SET_VALUE` routes to component `cdata->comp_id`, and that volume components read/write `cdata->chanv[]` with `cdata->num_elems` channels.

The proposed exact PGA1.0 packet fields were:

- `hdr.cmd`: `SOF_IPC_GLB_COMP_MSG | SOF_IPC_COMP_GET_VALUE` or `SET_VALUE`
- `hdr.size`: `sizeof(struct sof_ipc_ctrl_data) + 2 * sizeof(struct sof_ipc_ctrl_value_chan)`
- `comp_id`: `106` (PGA1.0)
- `cmd`: `SOF_CTRL_CMD_VOLUME = 0`
- `type`: `SOF_CTRL_TYPE_VALUE_CHAN_GET = 0` or `VALUE_CHAN_SET = 1`
- `index`: topology control index `1`
- `num_elems`: `2`
- channel values: channel 0/1, unity `65536` for SET_VALUE

No accepted GET_VALUE reply was obtained. The earlier attempt using command `0x60070000` returned `reply_cmd=0x10000000 err=-22`. No SET_VALUE was accepted and no PGA1.0 master-volume value was returned. The temporary helper was removed; normal playback topology was rebuilt and reloaded.


## PGA1.0 Master Volume GET with index=1

### CHAN_GET Packet

```text
hdr.size=108
hdr.cmd=0x50020000
comp_id=106
cmd=SOF_CTRL_CMD_VOLUME=0
type=SOF_CTRL_TYPE_VALUE_CHAN_GET=0
index=1
num_elems=2
chan0={channel=0,value=0}
chan1={channel=1,value=0}
```

Reply:

```text
err=0
reply_cmd=0x50020000
reply_error=0
hdr_size=108
```

The fixed reply accepted the request, but the returned channel values were not exposed by the helper's reply buffer. Therefore no trustworthy PGA1.0 master-volume value (channel 0/1) is reported from this run. No SET_VALUE was sent.

### COMP_GET Fallback

The CHAN_GET accepted, so the COMP_GET fallback was not triggered. No COMP_GET packet was sent in the final successful reload sequence.

### 440 Hz Result

No SET_VALUE was sent. The 440 Hz retest was not rerun for this GET-only query. Existing playback diagnostics remain stalled at LPIB 68640, DPIB 69024, LLP 212992, host_posn 66816, SD_CTL 0x2014001e, SD_STS 0x20. Capture RMS after normal reload remains to be measured if required.


## PGA1.0 Master Volume Value Readback Attempt

### CHAN_GET Result

Exact request fields:

- `hdr.size=108`
- `hdr.cmd=0x50020000`
- `comp_id=106`
- `cmd=SOF_CTRL_CMD_VOLUME=0`
- `type=SOF_CTRL_TYPE_VALUE_CHAN_GET=0`
- `index=1`
- `num_elems=2`
- `chanv` request entries: channel 0 and channel 1 initialized to zero in the request packet.

Reply:

- `err=0`
- `reply_cmd=0x50020000`
- `reply_error=0`
- `hdr_size=108`

The fixed reply header was accepted, but the returned channel values were not read from the reply payload. The driver did not log trustworthy `chan0.value` or `chan1.value` values.

### Interpretation

PGA1.0 master-volume state remains undetermined. No value of zero or non-zero was obtained, so no SET_VALUE was sent and no 440 Hz retest was performed as a result of this query.

The temporary reply-reader/helper was removed and `sof_ipc.c` was restored to its normal buildable state. `/dev/sndstat` remains `(play/rec)`.


## Reply Payload Readback from Existing CHAN_GET

No new CHAN_GET was sent. The previously accepted reply is represented by:

```text
hdr.size=108
hdr.cmd=0x50020000
comp_id=106
cmd=SOF_CTRL_CMD_VOLUME=0
type=SOF_CTRL_TYPE_VALUE_CHAN_GET=0
index=1
num_elems=2
reply_error=0
```

The reply header was preserved, but no saved `struct sof_ipc_ctrl_data` reply buffer was present in the normal cleanup build. Consequently, the two `chanv[]` entries could not be recovered:

- chanv[0].channel: not recorded
- chanv[0].value: not recorded
- chanv[1].channel: not recorded
- chanv[1].value: not recorded

Interpretation remains undetermined. No value of zero or non-zero was obtained, so no SET_VALUE was sent and no 440 Hz retest was performed from this readback attempt. `/dev/sndstat` remains `(play/rec)`.


## PGA1.0 chanv[] Reply Payload Readback Attempt

A CHAN_GET index=1 request was accepted previously:

- `hdr.size=108`
- `hdr.cmd=0x50020000`
- `comp_id=106`
- `cmd=SOF_CTRL_CMD_VOLUME=0`
- `type=SOF_CTRL_TYPE_VALUE_CHAN_GET=0`
- `index=1`
- `num_elems=2`
- Reply: `err=0`, `reply_error=0`, `reply_cmd=0x50020000`, `hdr_size=108`

A reply-buffer reader implementation was attempted, but `vendor/ipc/control.h` was not directly includable in the FreeBSD build because it depends on upstream `kernel/header.h`, and local incomplete control types prevented a safe build. The temporary source edit was removed and normal `sof_ipc.c` was restored.

Result:

- chanv[0].channel: not recorded
- chanv[0].value: not recorded
- chanv[1].channel: not recorded
- chanv[1].value: not recorded
- PGA1.0 master-volume state remains undetermined.
- No SET_VALUE was sent.
- No 440 Hz retest was performed from this readback attempt.
- `/dev/sndstat` remains `(play/rec)`.


## PGA1.0 Master Volume Value Readback Attempt — CHAN_GET index=1

Packet fields:

- `hdr.size=108`
- `hdr.cmd=0x50020000`
- `comp_id=106`
- `cmd=SOF_CTRL_CMD_VOLUME=0`
- `type=SOF_CTRL_TYPE_VALUE_CHAN_GET=0`
- `index=1`
- `num_elems=2`

Reply fields parsed from `struct sof_pga1_reply_fixed` at `offsetof(..., chanv)`:

```text
chan0={channel=0,value=65536}
chan1={channel=1,value=65536}
reply_error=0, reply_cmd=0x50020000, hdr_size=108
```

Interpretation: PGA1.0 master volume is not zero/muted. Both channels are at unity gain (`65536`). No SET_VALUE was sent and no 440 Hz retest was performed as a volume result; the stall is not explained by PGA1.0 master mute/zero gain.


## DSP Trace Window Decoding with .ldc

### Files

- LDC: `/boot/firmware/sof-tgl.ldc`
- Repository copy: `firmware/sof-tgl.ldc`
- Raw trace dump: `trace_dump.bin` (1024 bytes, 64 × 16-byte rows)
- Playback: 440 Hz sine, 48 kHz, S32 stereo

### Dump Result

The stalled attempt failed at 74% with `Invalid argument`. The raw dump was captured while the module remained loaded. It contains the same recurring 16-byte pattern observed in dmesg, with values changing in timestamp-like words.

### LDC Decoding Status

The `/boot/firmware/sof-tgl.ldc` file has an SOF `Logs` header and a static log-entry table. A minimal local decoder was not completed in this pass, so trace addresses were not mapped to playback format strings. No decoded playback component, pipeline, buffer, HDA, or XRUN error string is claimed here.

No trace address was resolved to a textual log entry, and therefore no playback-specific decoded trace string is reported.

### Raw Confirmation from the Same Attempt

```text
LPIB=68640 DPIB=69024 LLP=212992 host_posn=66816
SD_CTL=0x2014001e SD_STS=0x20
chn_write(): dsp0.virtual_play.0: play interrupt timeout, channel dead
playback stopped: SD7 CTL=0x00040000 link CTL=0x00000000 PPCTL=0x40000081
```

Heard: no clean 440 Hz tone was confirmed; the tone attempt failed at 74%.


## sof-logger Decoded Trace Result

### Command Used

```sh
sof-logger -n -l /boot/firmware/sof-tgl.ldc -i trace_dump.bin
```

The initial command without `-n` failed because `/sys/kernel/debug/sof/fw_version` was unavailable. `-n` skipped firmware checksum/version comparison and decoded the saved DMA trace dump.

### Decoded Output Summary

The dump decoded successfully. The recurring playback-related trace string was:

```text
ERROR hda_dma_link_check_xrun(): underrun detected
```

It was repeated approximately every 2 ms from 1.998 ms through 100.000 ms. No `PGA`, `MIXER`, `PCM0P`, `HDA0.OUT`, buffer, pipeline, scheduler, component, or format-conversion error string was identified in the decoded output.

### Interpretation

The LDC confirms repeated link-side underrun/XRUN detection by `hda_dma_link_check_xrun()` in `src/platform/intel/hda/hda-dma.c:948`. This is the first decoded firmware evidence from the trace dump and is consistent with the link DMA not receiving or retaining enough data to avoid an underrun.

### Correlated Playback Attempt

- 440 Hz sine, 48 kHz, S32 stereo, 3 seconds.
- SoX reached 74% and returned `Invalid argument`.
- `chn_write(): dsp0.virtual_play.0: play interrupt timeout, channel dead`.
- Pinned positions: LPIB `68640`, DPIB `69024`, LLP `212992`, host_posn `66816`, SD_CTL `0x2014001e`, SD_STS `0x20`.

Heard: no clean 440 Hz tone was confirmed.


## Link DMA Underrun and Pipeline 1 Recovery

### Pipeline 1 Scheduler

- Pipeline 30: period `1000`, priority `0`, mips `100000`, frames per sched `0`, core `0`, time domain `1`.
- Pipeline 1: period `1000`, priority `0`, mips `5000`, frames per sched `0`, core `0`, time domain `1`.
- Pipeline 1 scheduler component: comp `110`, sched_id `108` (`HDA0.OUT`) for pipeline 1.
- `BUF1.1`: comp `107`, pipe `1`, size `768`, caps `0x41`.
- HDA0.OUT: comp `108`, pipe `1`, frame_fmt `S32_LE`, DAI link_dma_ch `1`.

### Concrete Edge Failure

The latest reload reported:

```text
playback COMP_CONNECT 106 -> 107 ('PGA1.0' -> 'BUF1.1')
playback COMP_CONNECT 107 -> 108 ('BUF1.1' -> 'HDA0.OUT')
playback connect 'BUF1.1' -> 'HDA0.OUT' failed: 5
```

The host returned `EIO` (`5`) at the final downstream edge. `sof_ipc_tx()` maps negative DSP replies to `EIO`, so this line alone does not establish a firmware `ENOENT`. In this attempt the function returns immediately after this failure, before sending playback `PIPE_COMPLETE`.

### Link Geometry

- PPLC `0x990`, stream_index `8`, link block `0xc40`.
- Link format `0x0031`.
- Link DAI channel/link DMA: `link_dma_ch=1`.
- Host ring remains 48 × 4096 bytes / CBL 196608 / LVI 47 / host_period_bytes 4096.
- Link CBL/LVI entry geometry could not be reported reliably from PPLC in this pass; PPLC is not a host-style SD BDL and has no separate host BDL/entry log yet.

### Interpretation

The last recorded recovery attempt had an accepted upstream path through PGA1.0/BUF1.1, but the final `BUF1.1 -> HDA0.OUT` `COMP_CONNECT` failed with host `EIO`. The firmware reply for this particular attempt must be checked before identifying the DSP error. Earlier successful connections and trace captures were separate attempts.

No larger-link-period or tone test was run in this recovery pass.

## Capture Regression and Scheduler ID Revert

- The latest commit changed playback `PIPE_NEW.sched_id` from DAI component `108` to scheduler component `109` or `110`. It also changed the capture `PIPE_NEW.sched_id` from `dmic_dai->comp_id` (component `3` in the earlier capture logs) to `dmic_sched->comp_id` (`10`). The capture scheduler component ID itself remained `10`.
- Playback `sched_id` was restored to `path[8]->comp_id` (`108`); the capture assignment was left unchanged as requested. `make clean && make` succeeded.
- After reload, firmware reached `FW_READY` and the DMIC DAI configuration was sent, but capture `PIPE_COMPLETE` (`0x30130000`) was rejected: `reply_cmd=0x10000000`, DSP error `-22` (`EINVAL`). The driver converted this to host `EIO` (`5`), and attach failed. `/dev/sndstat` reported no devices. No capture was recorded, so RMS is unavailable.
- The capture `sched_id` change in the latest commit is a plausible cause, but is not confirmed: reverting the playback assignment alone did not restore capture. Testing the previous DMIC `sched_id` requires permission to change the capture scheduler assignment.
- The original playback pipeline 1 assignment is `comp_id=110`, `pipeline_id=1`, `sched_id=108`; prior logs showed `period=1000` and `frames_per_sched=0`. The latest reload did not reach playback `PIPE_NEW`, so its reply was not reverified.
- HDA0.OUT `COMP_NEW` fields and reply, and the exact `107 -> 108` firmware reply, were not reverified because capture did not initialize. It is not established whether the earlier edge failure was DSP `ENOENT`. No playback tone was run.

## Capture sched_id Restoration

- Capture `PIPE_NEW.sched_id` was restored from the scheduler component ID `10` to `dmic_dai->comp_id` (`3`). The capture scheduler `comp_id` remains `10`. Playback `sched_id` remains `108`.
- `make clean && make` succeeded. After module unload and reload, the driver attached and logged `DMIC capture pipeline configured & ready`, which is reached after an accepted capture `PIPE_COMPLETE`.
- `/dev/sndstat` showed `pcm0` as `(rec)`, not `(play/rec)`, because playback topology initialization failed. A three-second 48 kHz stereo S32 recording had RMS `0.000338`. After adding diagnostic logging and reloading again, capture remained available with RMS `0.000409`.
- Playback pipeline 1 `PIPE_NEW`: `comp_id=110`, `pipeline_id=1`, `sched_id=108`, `period=1000`, `frames_per_sched=0`, `core=0`, `reply_cmd=0x30100000`, DSP `reply_err=0`.
- HDA0.OUT has parsed widget `comp_id=108`, `pipeline_id=1`, `core=0`, `dai_index=0`, and topology widget type `DAI_LINK_OUT` (`13`). No HDA0.OUT `COMP_NEW` was sent: the creation branch handles `DAI_OUT` (`5`) but not `DAI_LINK_OUT`. Therefore no `SOF_COMP_DAI` message or firmware reply exists for this widget. Earlier `widget 'HDA0.OUT' created` messages were misleading and do not establish component creation. The diagnostic log now reports this widget as not created without changing playback setup behavior.
- `COMP_CONNECT` used `source_id=107`, `sink_id=108` and received `reply_cmd=0x10000000`, DSP `err=-22` (`EINVAL`). The transport mapped that reply to host `EIO` (`5`). This is not a DSP `ENOENT` result. The missing HDA0.OUT component is a concrete setup defect consistent with the rejected edge, but the firmware's specific reason for returning `EINVAL` has not been independently proven.
- No playback tone was run, no scheduler IDs were changed during playback investigation, and host playback geometry was unchanged.

## HDA0.OUT DAI_LINK_OUT Creation Fix

- The playback component-creation branch now handles `DAI_LINK_OUT` as well as `DAI_OUT`. It fills the DAI index and type from the parsed topology widget. Existing component header initialization appends the topology UUID extension when present.
- After `make clean && make` and module reload, the driver attached. HDA0.OUT `COMP_NEW` sent `cmd=0x30010000`, `size=96`, `ext_data_length=16`, `comp.id=108`, `comp.type=2` (`SOF_COMP_DAI`), `pipeline_id=1`, `core=0`, `dai_index=0`, `direction=0` (playback), and `dai.type=3` (`SOF_DAI_INTEL_HDA`). The DSP reply was `reply_cmd=0x30010000`, `err=0`.
- The log confirms this ordering: HDA0.OUT `COMP_NEW`; `COMP_CONNECT` `107 -> 108`, reply `reply_cmd=0x10000000`, `err=0`; HDA `DAI_CONFIG`, reply `reply_cmd=0x10000000`, `err=0`; then `PIPE_COMPLETE` accepted for pipelines 30 and 1. `DAI_CONFIG` specifies HDA type `3`, DAI index `0`, and `link_dma_ch=1`; its IPC structure identifies the DAI by type and index, not by component ID.
- `/dev/sndstat` reported `(play/rec)` after reload and after testing.
- One three-second 440 Hz, 48 kHz stereo S32 tone write reached 74% and failed with `Invalid argument`; the kernel reported a playback interrupt timeout. Audible output could not be independently assessed by the agent, so a clean tone is not confirmed. The last 250 captured poll samples had unchanged `LPIB=68640`, `DPIB=69024`, `LLP=212992`, and `host_posn=66816` across timestamps `100209` and `100210`, with `SD_CTL=0x2014001e` and `SD_STS=0x20`. These samples do not establish whether positions advanced earlier.
- The driver dumped the BAR4 trace window during the stalled attempt. The 64 logged rows were reconstructed as a 1024-byte little-endian binary and decoded with `sof-logger -n -l /boot/firmware/sof-tgl.ldc -i <dump>`. The decoded trace still repeatedly reports `ERROR hda_dma_link_check_xrun(): underrun detected` at approximately 2 ms intervals. Thus successful creation and connection did not eliminate the previously observed underrun or stall.
- A three-second capture after the failed tone had RMS `0.000393`. Capture and playback scheduler assignments and host playback geometry were not changed for this fix.

## 16-bit Host Playback Format Test

- The complete topology remained accepted. For the temporary test, the playback OSS channel and host component were configured as S16_LE, PCM_PARAMS used `frame_fmt=0` (S16_LE), `sample_valid_bytes=2`, and `sample_container_bytes=2`, and SD7 read back `0x0011`. The link and codec DAC both read back `0x0031`. In the HDA format encoding, bits 3:0 contain channels minus one and bits 6:4 encode sample size; `0x0011` is 48 kHz stereo 16-bit.
- The tone was generated with `sox -n -r 48000 -b 16 -c 2 <temporary-tone16.wav> synth 3 sine 440` and played with `sox <temporary-tone16.wav> -t ossdsp /dev/dsp0`. SoX warned that generation dither clipped 65 samples. Two playback writes each completed at 100% without a write error. Audible quality was not independently assessed, so a clean 440 Hz tone is not confirmed.
- During the second S16 write, successive samples showed `LPIB=38208 -> 76800`, `DPIB=38592 -> 77184`, `LLP=9585 -> 19199`, and `host_posn=38016 -> 76032`. Host positions subsequently wrapped as expected for a ring. No fresh trace was decoded for this test because the write did not stall; the absence of an underrun has not been established.
- Important correction to the preceding comparison: the source used by the earlier failed run configured OSS and SD7 as S32, but sent PCM_PARAMS as S16 with two-byte samples. Therefore that run was a mismatched host-format experiment, not a verified S32-to-24-bit test. It stalled at 74% and its trace reported link underruns.
- After the S16 tests, playback OSS, host component, SD7, and PCM_PARAMS were restored to consistent S32. PCM_PARAMS read back in the driver log as `frame_fmt=2` (S32_LE), `sample_valid_bytes=4`, and `sample_container_bytes=4`, with SD7 `0x0041` and link `0x0031`. A new three-second S32 tone write also completed at 100%, with LPIB, DPIB, LLP, and host_posn advancing. Audible quality and absence of DSP underrun were not verified. These results do not isolate an S32-to-24-bit conversion defect; the prior mismatch is a plausible contributor but its causal role remains unproven.
- The host ring geometry was unchanged: CBL `196608`, LVI `47`, 48 entries of `4096` bytes; in this run the host BDL address was `0x7c1000` and host audio buffer address `0x7c2000`. A detailed link-buffer geometry investigation was conditional on the S16 test stalling and was not performed. The existing diagnostic labels `PPLC_CBL` and `PPLC_LVI` are not validated link CBL/LVI readbacks; the zero values logged at setup do not establish link buffer or period size.
- Following the final S32 rebuild and reload, a three-second capture had RMS `0.000339`; `/dev/sndstat` reported `(play/rec)`. The S16 playback poll log was temporarily throttled to retain register samples and then restored. Capture scheduling and host ring geometry were not changed.

## Consistent S32 Configuration, Trace Re-Decode, and Link Geometry

- The earlier stalled run used mismatched host formats: OSS and SD7 were S32, while PCM_PARAMS used S16 with two-byte samples. This mismatch is a plausible contributor, not a proven sole cause. With consistent S32 settings, fresh three-second 440 Hz tone writes completed at 100% without a write error, and host and link positions advanced.
- After a module reload, the consistent S32 run used PCM_PARAMS `frame_fmt=2` (S32_LE), `sample_valid_bytes=4`, and `sample_container_bytes=4`; SD7 read back `0x0041`, and link and codec DAC read back `0x0031`. Host CBL was `196608`, LVI `47`, and host period `4096` bytes. A sample showed `LPIB=76416 -> 153216`, `DPIB=77184 -> 153984`, `LLP=9576 -> 19176`, and `host_posn=76032 -> 152064`.
- Playback stop dumped all 64 rows from BAR4 `0xe0000-0xe03ff` with temporary diagnostic instrumentation. Every word was zero. The offset-checked 1024-byte dump was decoded using `sof-logger -n -l /boot/firmware/sof-tgl.ldc -i <dump>`; the decoder emitted no trace entries and reported `Skipped 1008 bytes after the last statement`. No underrun or other playback trace string was observed in this sampled window, but the result is inconclusive: an all-zero window does not verify active trace collection, retention, filtering, or absence of underruns. The earlier decoded underrun was from the mismatched run and is not evidence that the present run underruns.
- The host ring is distinct from the link gateway configuration: this run logged host BDL `0x7c1000` and host audio buffer `0x7c2000`. PPLC `0x990` is the link-stream control/format block selected with stream index `8`; the configured HDA DAI uses `link_dma_ch=1`, and its link stream format is `0x0031`. These values do not supply a verified link buffer address, size, period, or period count. `BUF1.1` topology size `768` is not a measured link DMA gateway buffer size.
- In the locally available SOF source at revision `5b2974d00`, `src/audio/dai.c` computes and allocates a DSP-side DMA buffer and software scatter-gather periods, and `src/drivers/intel/hda/hda-dma.c:hda_dma_set_config()` requires contiguous equal-sized periods and programs gateway `DGBBA` (offset `0x04`, buffer base) and `DGBS` (offset `0x08`, total buffer size). Period bytes and count are held in firmware configuration/state; this reference implementation does not program a host-style link BDL. Tiger Lake gateway address definitions are in `src/platform/tigerlake/include/platform/lib/memory.h`. Correspondence of this source to the loaded firmware and host access to those gateway registers were not established, so actual runtime link buffer and period geometry remain unverified.
- Temporary trace and polling instrumentation was removed, the module rebuilt and reloaded with consistent S32 unchanged, and `/dev/sndstat` showed `(play/rec)`. A final three-second capture had RMS `0.000286`.
- Audible quality of the consistent S32 playback has not been assessed by the agent. The user needs to listen to the 440 Hz tone and confirm whether it is a clean tone or the deterministic rustle previously described.

## Host Ring Content vs DSP Pipeline Output

- The user reports a deterministic rustle that continues with the same pattern after Audacity stops sending the 440 Hz tone. This is important evidence, but it does not by itself establish whether the stream has stopped, whether old samples are repeating, or where the artifact originates.
- The instrumented driver played `/tmp/sof-listen.vYQCosrQ/tone440-s32.wav`, a verified 48 kHz stereo S32 440 Hz tone. A single unsynchronized CPU snapshot during playback scanned the 196608-byte host DMA ring and found 19072 nonzero 32-bit words. Its first 128 bytes were zero; the first observed nonzero region began at byte offset 16392. A snapshot can race with PCM writes and clearing, so it is not an atomic view of the entire ring.
- The first eight nonzero stereo frames were these 32-bit hexadecimal words (each value occurs once in each channel):

```text
01610000 01610000 02c10000 02c10000
04200000 04200000 057a0000 057a0000
06d00000 06d00000 08200000 08200000
096a0000 096a0000 0aab0000 0aab0000
```

- The source WAV's first nonzero frames begin `01d79083`, `03ad90ac`, `05807174`, `074ea67b`, `0916a759`, `0ad6f0e8`, `0c8e0691`, `0e3a738e` in each channel. Corresponding positive sample ratios are approximately `0.7486-0.7498`; the ring words are quantized to 16-bit steps in 32-bit containers. The captured short sequence is consistent with a scaled and quantized version of the tone, not an exact byte-for-byte match. Its scaling and quantization source was not established.
- `PCM0P` COMP_NEW logged component `100`, pipeline `30`, core `0`, `frame_fmt=2` (S32_LE), direction `0` (playback), `no_irq=0`, UUID extension length `16`; creation was accepted by the driver's IPC check. PCM_PARAMS logged component `100`, page-table physical address `0x7c0000`, size `196608`, pages `48`, direction `0`, stream tag `1`, four valid bytes and four container bytes, host period `4096`; the driver logged PCM_PARAMS accepted. The same run logged host BDL `0x7c1000` and audio ring `0x7c2000`. The driver constructs the compressed page table from that ring address. This is host-side configuration evidence, not a readback of PCM0P's internal firmware state or proof of its DMA reads.
- No gateway `DGBBA`/`DGBS` runtime values or DSP buffer samples were captured: the available BAR mappings do not establish safe host access to those DSP gateway registers or dynamically allocated intermediate buffers. `BUF30.0`, `BUF1.1`, and HDA gateway contents therefore remain unknown; successful COMP_CONNECT replies are not a content-flow measurement. It is not possible to determine from this experiment whether host content reaches the DSP output or whether the output is fixed independently of host data.
- The local `essxsof` reference uses a different, simpler SSP0/ES8336 graph: host ID `1` -> 768-byte buffer ID `2` -> SSP DAI ID `3`, with S24_4LE PCM_PARAMS and a 49152-byte host ring. Its zero-initialized page-table address/page count differ from this driver, but the firmware build's page-table behavior is unverified; the SSP reference is not proof of the correct HDA configuration or of DSP buffer contents.
- Temporary logging was removed, the module rebuilt and reloaded, `/dev/sndstat` showed `(play/rec)`, and a three-second capture had RMS `0.000729`. Capture code, scheduler IDs, and playback host geometry were not changed.

## Compressed Page Table Verification

During a 440 Hz S32 playback run, temporary instrumentation logged the bytes immediately after `sof_build_compressed_page_table()` wrote the host DMA allocation. The table address was `0x7c0000`, the host ring started at `0x7c2000`, and PCM_PARAMS specified 48 pages. Each row below shows one five-byte entry followed by its independently decoded 20-bit PFNs:

```text
pair  bytes             PFN0   PFN1
00    c2 07 30 7c 00    007c2  007c3
01    c4 07 50 7c 00    007c4  007c5
02    c6 07 70 7c 00    007c6  007c7
03    c8 07 90 7c 00    007c8  007c9
04    ca 07 b0 7c 00    007ca  007cb
05    cc 07 d0 7c 00    007cc  007cd
06    ce 07 f0 7c 00    007ce  007cf
07    d0 07 10 7d 00    007d0  007d1
08    d2 07 30 7d 00    007d2  007d3
09    d4 07 50 7d 00    007d4  007d5
10    d6 07 70 7d 00    007d6  007d7
11    d8 07 90 7d 00    007d8  007d9
12    da 07 b0 7d 00    007da  007db
13    dc 07 d0 7d 00    007dc  007dd
14    de 07 f0 7d 00    007de  007df
15    e0 07 10 7e 00    007e0  007e1
16    e2 07 30 7e 00    007e2  007e3
17    e4 07 50 7e 00    007e4  007e5
18    e6 07 70 7e 00    007e6  007e7
19    e8 07 90 7e 00    007e8  007e9
20    ea 07 b0 7e 00    007ea  007eb
21    ec 07 d0 7e 00    007ec  007ed
22    ee 07 f0 7e 00    007ee  007ef
23    f0 07 10 7f 00    007f0  007f1
```

All 48 PFNs match successive 4 KiB ring pages, from physical `0x7c2000` through `0x7f1000` inclusive. The logged bytes are a CPU-side snapshot immediately after construction, not a DSP readback. The encoder matches `ipc_parse_page_descriptors()` in the local SOF checkout's `src/ipc/ipc3/host-page-table.c`: each pair is two little-endian 20-bit PFNs packed into five bytes. Neither the builder nor that decoder selects an encoding based on S16, S24, or S32 PCM format.

The table's captured contents and packing are correct for this run, so a wrong encoded PFN in this snapshot is not the explanation for the rustle. This does not establish that the DSP fetched or used the table, nor exclude other address translation, synchronization, or playback-pipeline issues. In the local SOF reference, host-page-table processing is conditional on `CONFIG_HOST_PTABLE`; the running firmware's build configuration is unknown. The DSP gateway and intermediate buffer contents remain unread, so host-content-to-output flow remains unresolved. The local `essxsof` reference sends zero-initialized page-table address and count and configures a host HDA BDL separately; that is not proof of the loaded firmware's behavior.

`mixer pcm` reported `pcm.volume=0.75:0.75`, `pcm.mute=off`, consistent with the previously measured roughly 0.75 sample ratio, although the processing path was not independently isolated. The exact file used for that comparison, `/tmp/sof-listen.vYQCosrQ/tone440-s32.wav`, is reported by `soxi` as **32-bit signed integer PCM**, not 16-bit. The observed 16-bit-step quantization in the ring is not explained by this file's stated precision; its origin remains unverified.

Temporary page-table and polling diagnostics were removed. The module rebuilt and reloaded successfully; `/dev/sndstat` reported `(play/rec)`, and a three-second capture had RMS `0.000333`. No capture path, scheduler ID, or playback ring geometry was changed.

## Two-Tone Content Test and Stream Tag Collision Fix

- The playback host stream tag was tested at `2` instead of `1`, with capture tag `1` and link tag `2` unchanged. The running SD7 control readback was `0x0024001e`, whose tag field is `2`, but LPIB/DPIB and host position stayed at `0`, LLP stayed at `96`, and the 440 Hz SoX write failed at 0% with `Invalid argument` after a playback interrupt timeout. The audible result was not assessed by the agent.
- Host tag `3` was also tested without changing link tag `2`: PCM_PARAMS and TRIG_START were accepted, SD7 control read `0x0034001e`, but LPIB/DPIB and host position stayed at `0`, LLP at `96`, and the tone write failed at 0% after an interrupt timeout. The cause of these failures is not established. Playback host tag `1` was restored because both alternate tags regressed playback; calling the original shared capture/playback tag a proven collision or a fixed bug is not supported by these results.
- With host tag `1` restored, the 440 Hz and 880 Hz, 48 kHz stereo S32 tone writes each completed at 100%. The 440 Hz ring snapshot, starting at offset `16392`, contained stereo frame pairs `01610000`, `02c10000`, `04200000`, `057a0000`, `06d00000`, `08200000`, `096a0000`, `0aab0000`. The 880 Hz snapshot, also starting at offset `16392`, contained `02c10000`, `057a0000`, `08200000`, `0aab0000`, `0d110000`, `0f4b0000`, `11520000`, `131d0000`. The first sample of each frame is repeated in both channels. These unsynchronized short snapshots show different host-ring content; they do not prove what the speaker output contains.
- On the 440 Hz tag-1 run, positions advanced, for example `LPIB=76416 -> 153216`, `DPIB=77184 -> 153984`, `LLP=9586 -> 19186`, and `host_posn=76032 -> 152064`; `SD_CTL=0x2014001e`. The user subsequently reported that both files produce exactly the same audible pattern: noise, pause, rustle. The agent did not independently hear or measure the output. The different host-ring samples and matching reported sound indicate an output problem but do not by themselves establish where in the DSP, link, or codec path it occurs.
- The exact file previously sampled, `/tmp/sof-listen.vYQCosrQ/tone440-s32.wav`, is reported by `soxi` as 32-bit signed integer PCM, despite the user's reported 16-bit display in Audacity. The file or Audacity display interpretation may differ; the reason for the discrepancy and the host-ring quantization remains unverified. The generated 880 Hz file `/tmp/sof-two-tone.AZA6emZM/tone880-s32.wav` also reports 32-bit signed PCM.
- Temporary ring instrumentation was removed and the module rebuilt and reloaded with host tag `1`; `/dev/sndstat` showed `(play/rec)`. A three-second capture had RMS `0.000615`. No capture path, scheduler IDs, or playback host ring geometry were changed.

## PPLC Link Stream Geometry Fix

### Register Map Correction

- The requested PPLC CBL/LVI fields do not exist. Linux HD-audio register definitions identify PPLC `+0x00` as PPLCCTL, `+0x04` as PPLCFMT, `+0x08` as PPLCLLPL, and `+0x0C` as PPLCLLPU. PPLC `+0x08/+0x0C` are the 64-bit link-position pointer, not CBL/LVI.
- Before this correction, `sof_prepare_playback_link()` wrote only PPLC control and format and the tag/format values were read back as expected. The old diagnostic incorrectly labeled reads from `+0x08/+0x0C` as `PPLC_CBL=0` and `PPLC_LVI=0`; these zeros were pre-start LLP readbacks, not missing buffer geometry.
- A trial write of CBL `768` and LVI `1` to those offsets was ignored by the device: the following readback remained zero. Those writes were removed. The source now labels the fields as PPLC LLP, and does not write them as geometry.
- SOF IPC3 reference `hda_dma_set_config()` programs the DSP gateway's DGBBA/DGBS, separately from PPLC. Its HDA DMA period count is 2. Given the playback pipeline's 1000 us period, 48 kHz, stereo S32 format, the calculated period is 384 bytes and a reference-derived gateway-size candidate is 768 bytes. The actual firmware DGBBA/DGBS and period state are not host-readable/verified in this run; 768 bytes is not a validated PPLC CBL.

### Playback Test Results

- The rebuilt driver still returns `ETIMEDOUT` at the PPLC RUN poll. Last captured setup state: PPLC control `0x00200000` (stream tag present, RUN clear), old mis-labeled LLP-low/high readback `0x00000000/0x0000`, format `0x0031`. No PPLC CBL/LVI readback exists.
- The host SD7 RUN poll was not reached, and SOF `TRIG_START` was not sent or accepted. No playback DMA position sample was produced for this failed start: LPIB, DPIB, LLP advancement, and `host_posn` are unavailable; DMA did not enter the running test window.
- `ossplay -d /dev/dsp0 tone440-s32_1.wav` (48 kHz stereo S32) returned `Invalid argument` (exit 4). No clean output or artifact could be assessed because the stream did not complete.
- `ossplay -d /dev/dsp0 drama.wav` (11.025 kHz mono S16) returned `Operation timed out` (exit 4) at PPLC RUN. No clean output or artifact could be assessed.

### Format Negotiation and Capture

- The playback channel advertises only S32_LE stereo at 48 kHz (`sof_pcm.c`, `sof_chan_init()`). The current `dev.pcm.0.play.vchanformat` is `s16le:2.0`, rate 48000, mode `fixed`, with one playback vchan.
- `/dev/sndstat` flags include `PVCHANS` and `RVCHANS`, and its playback feeder chain includes `feeder_format(0x00200010 -> 0x00201000)`, so sound(4) playback vchan conversion is enabled. The native S32 hardware format and configured S16 vchan format differ. The exact OSS negotiation path for these two failed files is not isolated; the PPLC timeout prevents judging audible conversion quality.
- After playback tests, `ossrecord` captured 288000 samples over 3 seconds from `/dev/dsp0`; measured capture RMS was `0.000622` (non-zero).
- `/dev/sndstat` reported `pcm0: <Intel Tiger Lake-LP SOF Audio Controller>` with `(1p:0v/1r:0v)`, one playback and one record device, PVCHANS/RVCHANS enabled, and `No devices installed from userspace.`

### Status

The requested PPLC CBL/LVI fix is not applicable: those offsets are LLP registers, and no PPLC CBL/LVI write was retained. The observed failure is that PPLC RUN does not latch; the cause remains unresolved. DSP gateway DGBBA/DGBS configuration is an unverified candidate, not a confirmed root cause. Capture remains non-zero; playback, DMA advancement, and audible quality are not confirmed.

## PPLC RUN Latch Failure — Gateway and Register Investigation

This section supersedes the earlier single-run wording above where it described the PPLC RUN timeout and the matching-format file's `Invalid argument`. A later traced run of the same matching-format file completed successfully; a following `drama.wav` run still timed out at PPLC RUN.

### DSP Gateway Configuration

- The HDA `DAI_CONFIG` sent by this driver has `type=SOF_DAI_INTEL_HDA` (`3`), `dai_index=0`, `flags=SOF_DAI_CONFIG_FLAGS_HW_PARAMS` (`1`), `link_dma_ch=1`, `rate=48000`, and `channels=2`. It is accepted by firmware. `link_dma_ch=1` selects the HDA link DMA channel; this IPC does not contain DGBBA or DGBS.
- In the SOF IPC3 reference, `DAI_CONFIG` invokes the physical DAI configuration and stores the DAI component's config. `dai_config_dma_channel()` uses `hda.link_dma_ch` to select the channel. It does not allocate the stream buffer or write DGBBA/DGBS by itself.
- The stream-parameter path is `SOF_IPC_STREAM_PCM_PARAMS` -> `pipeline_params()` -> `pipeline_prepare()`. DAI `.params()` (`dai_common_params()`) obtains the DMA period count/alignment, allocates the DSP-side DAI DMA buffer, creates its scatter-gather elements, and configures the DAI stream. DAI `.prepare()` then calls `dma_set_config_legacy()`, which dispatches to `hda_dma_set_config()`.
- `hda_dma_set_config()` requires a non-empty SG list, equal-sized contiguous elements, a link DMA configuration with timer/IRQ scheduling disabled, a buffer length aligned to the HDA DMA burst alignment, and a base address aligned to the HDA DMA address alignment. The DAI layer allocates the DSP buffer and SG list; `hda_dma_set_config()` validates them and writes the gateway DGBBA/DGBS registers.
- The current host receives an accepted playback `PCM_PARAMS` reply. In the IPC3 reference, that reply is sent only after `pipeline_params()` and `pipeline_prepare()` succeed. The params/prepare walkers propagate in the playback direction across connected pipelines; this topology gives both playback pipelines scheduler component ID `108`. Thus the source path indicates that DAI prepare and gateway `set_config` should have run, assuming the loaded firmware follows this reference. This is indirect evidence, not a DGBBA/DGBS readback.
- DGBBA/DGBS are accessed through the firmware DMA driver's `dma_chan_base()` I/O address and `dma_chan_reg_read/write()` helpers. The IPC3 interface used here has no gateway-register query; the host driver has no verified BAR mapping for that firmware DMA base. No raw gateway register read was attempted because the address mapping is not established. Actual runtime DGBBA/DGBS values remain unverified.
- The SOF HDA DMA reference uses a two-period count. With the topology's 1000 us period and 48 kHz stereo S32 stream, the calculated candidate is 384 bytes per period and 768 bytes total. This is only an expected DSP gateway size; it is not a PPLC register value or runtime readback.

### PPLCCTL Decode

- PPLC is at `0x990`, for link stream index `8`; PPLCFMT reads `0x0031` (48 kHz, stereo, 24-bit link format). The host stream tag remains `1`; the separate link stream tag is `2`, and HDA DAI `link_dma_ch=1` selects channel index `1`.
- PPLCCTL `0x00200000` decodes to stream-tag field `[23:20] = 2`, RUN bit 1 clear, and stream-reset bit 0 clear. The PPLC tag is present and correct; RUN is the only non-reserved PPLCCTL control bit not set. The HDA PPLCCTL definition has no stripe or interrupt-enable fields. Stripe and IOCE/FEIE/DEIE belong to the host stream descriptor SD_CTL, so comparing PPLCCTL directly to capture SD0 CTL `0x2014001e` mixes two different register formats.
- The driver has observed both outcomes: for the exact-format tone, PPLC/SD7 start and SOF TRIG_START completed once (`playback start return result=0`); the subsequent `drama.wav` attempt logged PPLC RUN `ETIMEDOUT`, CTL `0x00200000`, before SD7 or TRIG_START. This is sequence-dependent in the available runs. No correlated LPIB/DPIB/LLP/host_posn advancement sample was retained for the successful run, so DMA position advancement and audible output are not confirmed.

### OSS Format and Error Path

- `sof_chan_setformat()` accepts only exact equality with `ch->fmts[0]`, initialized for playback as `SND_FORMAT(AFMT_S32_LE, 2, 0)`. A temporary log recorded `requested=0x00201000 advertised=0x00201000`; the callback accepted it. The temporary log was removed after the test.
- `truss` on `tone440-s32_1.wav` showed `SNDCTL_DSP_SETFMT`, `SOUND_PCM_WRITE_CHANNELS`, and `SNDCTL_DSP_SPEED` all succeed; the subsequent 1024-byte writes completed and the process exited 0. The previously reported matching-file `Invalid argument` did not reproduce.
- `truss` on `drama.wav` showed the same format/channel/rate ioctl calls succeed, followed by `write(2)` returning `ETIMEDOUT`. The failure is not rejection by `sof_chan_setformat()` or the vchan conversion path.
- Both traces also show `SNDCTL_SETSONG` and `SNDCTL_DSP_GETODELAY` (`0x80045017`) returning `EINVAL`; ossplay continues after those optional ioctls. The earlier user-visible `Invalid argument` was not reproduced in the traced run, so its original syscall cannot be assigned from current evidence.
- Playback vchan remains fixed `s16le:2.0` at 48 kHz with one vchan, while the parent channel is S32LE stereo at 48 kHz. `/dev/sndstat` shows `PVCHANS` and the `feeder_format(0x00200010 -> 0x00201000)` conversion. The S32 WAV passes negotiation; the S16 mono WAV also passes the format/channel/rate ioctl stage, then encounters the PPLC start timeout.

### Topology Checks

- The current path assigns component IDs `100+i`: `PCM0P=100`, `HDA0.OUT=108`, `PIPELINE.30.HDA0.OUT=109`, and `PIPELINE.1.HDA0.OUT=110`. `PIPE_NEW` sends pipeline IDs `30` and `1` respectively, with pipeline component IDs `109` and `110`. IPC3 defines these as distinct fields: `comp_id` identifies the pipeline object, while `pipeline_id` is the logical pipeline ID. They are not required to be equal. `PCM_PARAMS` for host component `100` is accepted.
- Both `PIPE_NEW` messages set `sched_id=108` (`HDA0.OUT`), so the host and DAI pipelines use the same scheduler component. The component is declared in pipeline `1`, not pipeline `30`; the shared scheduler ID is what lets IPC3 treat the connected playback pipelines as one scheduling chain. The reference checks shared scheduler identity when coordinating cross-pipeline triggers.
- Current order is: create both `PIPE_NEW` records; create components; connect all graph edges; send DAI `CONFIG`; then send `PIPE_COMPLETE` for pipeline components `109` and `110`. The accepted DAI_CONFIG and PIPE_COMPLETE replies show this order works for initialization in this run. No order or scheduler change was made.

### Latest Capture and Device Status

- A fresh 3-second `ossrecord` capture after these tests contained 288000 samples with RMS `0.001123`.
- `/dev/sndstat` reports `pcm0: <Intel Tiger Lake-LP SOF Audio Controller>` as `(1p:0v/1r:0v)`, with `PVCHANS`/`RVCHANS` enabled and no userspace-installed devices. The vchan settings are `s16le:2.0`, 48000 Hz, fixed, one playback vchan.
- The temporary format log has been removed; `make -B` passed and the clean module is loaded. Capture paths, capture scheduler ID, playback scheduler IDs, host stream tag `1`, and host playback geometry were not changed.

## Repeat Playback Retest — All Formats Reach Write Timeout

The earlier traced S32 run that exited 0 was not repeatable in the latest session. The user also reported four independent files timing out. I reran the known exact-format file and the four 48 kHz variants under `truss` with the SOF module active.

| File | WAV format | OSS setup ioctls | First audio write | Child result |
|---|---|---|---|---|
| `tone440-s32_1.wav` | 48 kHz, stereo, S32 | SETFMT, channels, speed succeeded | `ETIMEDOUT` | exit 4 |
| `drama_48kh_24bit_mono.wav` | 48 kHz, mono, S24 | SETFMT, channels, speed succeeded | `ETIMEDOUT` | exit 4 |
| `drama_48kh_16bit_mono.wav` | 48 kHz, mono, S16 | SETFMT, channels, speed succeeded | `ETIMEDOUT` | exit 4 |
| `tone48.wav` | 48 kHz, stereo, WAV PCM (bit depth not established by `file`) | SETFMT, channels, speed succeeded | `ETIMEDOUT` | exit 4 |
| `drama_48kh_16bit_stereo.wav` | 48 kHz, stereo, S16 | SETFMT, channels, speed succeeded | `ETIMEDOUT` | exit 4 |

`truss` child records show the first `write(2)` failing for every file (`1024` bytes except the S24 mono file's `1364` bytes). Each corresponding driver start attempt logs accepted playback `DAI_CONFIG` and `PCM_PARAMS`, PPLC `CTL=0x00200000`, then `playback HDA link RUN wait failed: err=60`; host SD7 RUN and SOF `TRIG_START` are not reached. This points to a common stream-start failure before sample-format differences can account for the observed result. No playback DMA position advancement or audible output was confirmed in this repeat set.

The traces include optional `SNDCTL_SETSONG` and `SNDCTL_DSP_GETODELAY` `EINVAL` returns; ossplay continues after both. `SNDCTL_DSP_SETFMT`, `SOUND_PCM_WRITE_CHANNELS`, and `SNDCTL_DSP_SPEED` succeed on all five files, so the fixed S16 stereo vchan-to-S32 hardware conversion does not reject the file formats before the write timeout.

After the repeat tests, a fresh 3-second capture read 288000 samples with RMS `0.000959`. `/dev/sndstat` remains `pcm0` SOF `(1p:0v/1r:0v)` with PVCHANS/RVCHANS; playback vchan is fixed S16LE stereo at 48 kHz and its feeder chain converts to the S32 hardware format. The latest result supersedes the earlier one-off successful S32 playback attempt for reproducibility: matching-format playback is not currently reliable, and this repeat set timed out for every tested file.

## PPLC RUN Latch — Link DMA Channel and RUN Bit Check

### Link DMA Channel Control

- The SOF HDA DMA channel's per-channel control register is `DGCS` at channel-base offset `0x00`; the HDA gateway registers are `DGBBA` `+0x04`, `DGBS` `+0x08`, and pointer/status registers follow. For link DMA channel index `1`, the register address is `dma_chan_base(hda_dma, 1) + 0x00`, where `dma_chan_base()` is the platform DMA base plus channel index times channel stride. The platform-specific DMA base/stride is internal to the DSP firmware and is not mapped by this FreeBSD driver.
- The actual enable bit is `DGCS_GEN`, bit 26 (`0x04000000`). The SOF IPC3 `hda_dma_set_config()` validates the SG list, writes DGBBA/DGBS (and DGMBS only for host DMA), builds a DGCS value beginning with `DGCS_FWCB`, optionally adds `DGCS_SCS`, and writes DGCS without setting GEN. The channel status becomes PREPARE.
- SOF's `hda_dma_start()` requires PREPARE and GEN clear, then calls `hda_dma_enable_unlock()`. For a link output (`DMA_DIR_MEM_TO_DEV`), that function sets `DGCS_GEN`; it does not set host-only `DGCS_FIFORDY`. This is the firmware DMA-channel start operation.
- No code in this FreeBSD host driver accesses the DSP HDA DMA channel's DGCS or writes its GEN bit. Its observable sequence is PPLC RUN, then host SD7 RUN, then SOF `TRIG_START`. Consequently the runtime DGCS value before the PPLC poll is unverified and is expected to remain configured-but-not-running if firmware starts the channel only from the later DAI trigger.
- The SOF `hda-dma.c` overview also describes a playback sequence where the host sets link-DMA DGCS.RUN before host DMA and before `TRIG_START`. The concrete source names the bit `DGCS_GEN` and shows `hda_dma_start()` setting it as a firmware DMA operation. This host-versus-firmware ownership/order discrepancy is unresolved for the loaded Tiger Lake IPC3 firmware. It makes a missing pre-PPLC link-channel start the leading candidate, but it does not prove that GEN must be set before PPLC RUN or that it is the cause of the latch failure.

### PPLC and Related Controls

- Linux `include/sound/hda_register.h` defines `AZX_PPLCCTL_RUN` as bit 1 (`0x2`) and `AZX_PPLCCTL_STRST` as bit 0 (`0x1`). PPLCCTL `[23:20]` is the stream-tag field. PPLCCTL has no stream-descriptor stripe bits and no IOCE/FEIE/DEIE interrupt-enable bits.
- The observed PPLCCTL `0x00200000` is tag 2, RUN=0, STRST=0. The host driver first asserts STRST and polls it set, deasserts STRST and polls it clear, then writes tag 2 with RUN and STRST clear. Thus the reset-release sequence and final reset state match the reference definition. The subsequent RUN write is the only PPLCCTL bit transition being polled.
- PPLCFMT `0x0031` is configured and read back. The driver also sets PPCTL global processing enable and the per-stream PROCEN bit before the PPLC start attempt. The Multiple Links LOSIDV register is written with `1 << link_tag`; link tag 2 corresponds to bit 2 and is set in the observed `LOSIDV=0xfffe` value. No evidence identifies a missing interrupt-enable, stripe, LOSIDV, or PPLC reset-release bit.
- PPLC CBL/LVI do not exist. PPLC `+0x08/+0x0C` are LLP low/high, and no gateway geometry writes were retained.

### Conclusion

The host log confirms PPLC RUN failed to latch in the pre-trigger test; it cannot read the DSP-private DGCS register to confirm the link channel's GEN state. No DGCS write was added because its address is not host-mapped. This initial conclusion is superseded by the reordered start experiment below, which moved PPLC RUN after firmware `TRIG_START` and observed a successful latch once. PPLC RUN remains intermittent.

## DGCS Ownership and Trigger Order Investigation

### Address Accessibility and Ownership

- The Tiger Lake SOF platform reference defines `GTW_LINK_OUT_STREAM_BASE(x) = 0x00072400 + x * 0x20`; therefore link channel 1 `DGCS` is at DSP-internal address `0x00072420` (`DGCS` offset `0x00`). It is not a host HDA BAR0 stream register or a verified BAR4 SRAM-window address.
- The host maps HDA BAR0 and DSP BAR4. BAR4 access in this driver is used for DSP SRAM/mailboxes/windows; no host mapping for the HDA link-DMA gateway register block was established. There is no IPC3 gateway-DGCS read/write command in the interface used here. The host cannot safely read or set `DGCS_GEN` through the mappings currently known.
- The host driver contains no DGCS access or write. No write to DSP-internal address `0x72420` was attempted.

### Firmware Trigger Path and Expected Bit Timing

- SOF IPC3 handles `SOF_IPC_STREAM_TRIG_START` in `ipc_stream_trigger()`, which calls `pipeline_trigger()` for timer-driven pipelines. The pipeline trigger walk first sends `COMP_TRIGGER_PRE_START`, then executes the `COMP_TRIGGER_START` walk.
- In the SOF IPC3 DAI component, `dai_comp_trigger_internal()` handles `COMP_TRIGGER_START` by calling `dma_start_legacy(dd->chan)` and then the DAI hardware trigger. `hda_dma_start()` checks the channel is in PREPARE with `DGCS_GEN` clear, then `hda_dma_enable_unlock()` sets `DGCS_GEN` for link output (`DMA_DIR_MEM_TO_DEV`). Thus the concrete firmware path sets GEN during the DAI START walk initiated by `TRIG_START`, before the synchronous trigger operation completes, if the pipeline reaches that DAI and its DMA channel is prepared.
- `hda_dma_set_config()` does not set GEN. It validates the list, writes DGBBA/DGBS, writes DGCS mode bits with GEN clear, and leaves the channel PREPARE. PCM_PARAMS/prepare configures it; TRIG_START's DAI START is the reference path that enables it.
- There is a documentation/ownership tension in the SOF HDA DMA overview, which describes the host setting link-DMA RUN before host DMA and before TRIG_START. The implementation uses firmware-private DGCS and sets GEN from `hda_dma_start()` during the TRIG_START pipeline walk. Since the host cannot address DGCS and the DAI trigger path is reached by TRIG_START, the FreeBSD experiment moved PPLC start after TRIG_START rather than trying an unsupported host MMIO write.

### Reordered Host Start Experiment

The experimental host sequence was changed to:

1. Set and poll host SD7 RUN.
2. Send SOF `TRIG_START` and wait for its accepted reply (firmware DAI trigger should call `hda_dma_start()` here).
3. Set and poll PPLC RUN.

Results with the reordered build:

- `tone440-s32_1.wav`: child `ossplay` exited 0; all traced writes completed. Logs show SD7 RUN `0x2014001e`, `TRIG_START accepted`, then `PPLC RUN after TRIG_START accepted: CTL=0x00200002`.
- In the same successful run, playback positions advanced: at pre-trigger SD7 LPIB/DPIB were `0/0`; after 100 ms they were `38400/39168`, and PPLC LLP advanced `0 -> 4825`. Subsequent once-per-second polls showed LPIB, DPIB, LLP, and host_posn advancing while the file played. Later samples plateaued after writes had progressed; the agent did not independently listen to the output, so audio quality is not certified.
- A subsequent `drama.wav` run: its first 20 writes completed, then a later write returned `EINVAL`; the kernel log for that attempt shows SOF `TRIG_START accepted` followed by `PPLC RUN after TRIG_START failed: err=60`, CTL `0x00200000`, LLP zero. This confirms reordering can allow the matching S32 start to latch but does not make the sequence reliable across subsequent starts.
- No DGCS readback was available, so the exact GEN value at either PPLC poll is unknown. The successful S32 run is consistent with firmware setting GEN during TRIG_START and the former host order polling PPLC too early. The later drama timeout shows that this timing explanation alone is incomplete; stale channel/gateway state or another firmware-side start condition remains possible, not proven.
- A fresh 3-second capture after the experiment contained 288000 samples with RMS `0.000336`. `/dev/sndstat` remained the SOF PCM with `(1p:0v/1r:0v)` and PVCHANS/RVCHANS enabled.

The reordered start is retained as the tested host sequence, but PPLC RUN remains intermittent. The evidence supports a trigger-order contribution for the successful matching-format run; it does not establish that the DSP firmware failed to set GEN, nor that DGCS GEN is the sole cause of the later failure. The once-per-second playback poll log throttle used to preserve start-stage messages remains enabled; it changes diagnostics only, not the capture path, scheduler IDs, host geometry, or stream tag.

## sof-logger Trace of the Stop/Restart State

### Capture Method and Trace Contents

- On each playback STOP/ABORT, the driver reads BAR4 `0xe0000-0xe03ff` and prints nonzero 16-byte rows as `win3[...]` to the kernel log. The 64 rows were reconstructed as 1,024-byte binary snapshots in `/tmp/step5_trace_failed_s32.bin`, `/tmp/step5_trace_failed_drama.bin`, `/tmp/step5_trace_s32_run1.bin`, and `/tmp/step5_trace_s32_run2.bin`, then decoded with `sof-logger -n -l /boot/firmware/sof-tgl.ldc -i <capture>`.
- All five fresh snapshots have the same SHA-256 digest (`af59a3353c50196a931285136dd98803d771ae85f9253f0e6d0fc16dc11d1af4`); the additional follow-up is `/tmp/step5_trace_s32_followup.bin`. The decoded window contains repeated `ERROR hda_dma_link_check_xrun(): underrun detected` records at roughly 2 ms intervals. It contains no `hda_dma_start()`, `hda_dma_stop()`, `DGCS_GEN`, or other per-attempt state transitions. The identical snapshots and repeating records mean this BAR4 window did not provide a usable distinction between the attempts; it is not evidence that the attempts had identical firmware state.
- The pre-existing `trace_dump.bin` was left untouched. Its decoded text also contains recurring link-underrun records, but it predates these runs and cannot be identified as the earlier successful S32 run's trace. No successful-run trace was available for a direct success-versus-failure comparison.

### Stop and Restart Results

- The host cleanup path sends `TRIG_STOP` when `play_streaming` is set, sends `DAI_CONFIG(HW_FREE)` when PCM is prepared, stops host SD7, clears PPLC RUN (with a PPLC reset fallback if RUN does not clear), then sends `PCM_FREE` and restores the saved stream-processing/IDV state. Kernel logs for the failed runs show `TRIG_STOP accepted`, `DAI_CONFIG HW_FREE accepted`, and `PCM_FREE accepted`.
- `DAI_CONFIG(HW_FREE)` is accepted by firmware, but neither this acknowledgment nor the captured trace reads back DSP-private DGCS. The cleanup's exact `DGCS_GEN` transition therefore remains unverified; the trace does not show whether firmware `hda_dma_stop()` ran or cleared GEN.
- The requested consecutive `tone440-s32_1.wav` attempts both failed. Each `ossplay` child exited 4 after a 1,024-byte write returned `ETIMEDOUT`; logs show host SD7 RUN, accepted `TRIG_START`, then PPLC RUN timeout with `CTL=0x00200000` and LLP zero, followed by the cleanup above. The preceding `drama_48kh_16bit_stereo.wav` attempt and one additional post-pair S32 attempt failed the same way. The fresh tests did not reproduce the earlier successful S32 start, so there is no new successful trace to compare.
- `/dev/sndstat` still reports the SOF PCM with one playback vchan at 48 kHz, converting S16 user data to S32 hardware format. No playback geometry, stream tag, capture path, or scheduler configuration was changed for these tests.

### Conclusion

The host-side cleanup is being reached and its IPC acknowledgments succeed after the failed PPLC start. The available firmware trace window is stale or otherwise non-discriminating for this question: it reports recurring link underruns but does not expose start/stop or GEN state. DGCS_GEN remains an unverified hypothesis, not a demonstrated cause of the intermittent PPLC RUN failure. A useful next trace requires a fresh firmware trace capture tied to each run, including at least one reproducible successful S32 attempt; no host write to DSP-internal DGCS was made.

## Early Trace Capture and Stop Path GEN Clear

### Early Snapshots

The driver now snapshots all 1,024 bytes at BAR4 `0xe0000-0xe03ff` immediately after the PPLC RUN poll returns, on either success or failure. It reads all words before logging them, with explicit begin/end markers and zero rows included. The reads are sequential, not an atomic hardware snapshot. A failed poll can take 50 ms, so even this earlier snapshot may miss short-lived start messages during the poll. The existing STOP/ABORT dump remains separate.

Eight `ossplay -d /dev/dsp0 tone440-s32_1.wav` attempts were made after diagnostic reloads. All eight timed out on a 1,024-byte write, with child exit 4; PPLC RUN did not latch after accepted `TRIG_START`. The four initial early snapshots each decode to 51 repeated `hda_dma_link_check_xrun(): underrun detected` records and no HDA start/stop or other start-phase messages. For runs 2-4, each early and stop snapshot is byte-for-byte identical; all four early snapshots also match each other. The three subsequent attempts with a verbose filter request behaved the same, and each early snapshot matched its stop snapshot. The final attempt after removing the temporary filter probe also failed and decoded as recurring underruns. Thus the earlier capture exposed no new start-phase message compared with STOP, and unchanged snapshots do not establish that the records belong to these attempts.

An intervening PCM start, not attributable to a particular file or completed playback from the available logs, did latch PPLC RUN and returned start result 0. Its complete early snapshot was all zeros; `sof-logger` returned no entries and reported `Skipped 1008 bytes after the last statement`. This differs from the failed snapshots but does not establish an absence of firmware messages or a successful S32 playback. No confirmed successful matching-file trace was captured. A separate driver attach self-test also latched PPLC RUN; it is not an `ossplay` result.

The snapshots and `truss` results are under `/tmp/sof-early.CjYOxfAf/`; decode with `sof-logger -n -l /boot/firmware/sof-tgl.ldc -i <capture>`. The `-n` option disables firmware/dictionary checksum verification, so matching the LDC to the running firmware is not independently established.

### Trace Level

The supplied LDC identifies distinct `hda-dma` and `dma-trace` contexts. The decoded underrun records are from `dma-trace`, so they do not prove the effective `hda-dma` level. The LDC contains HDA DMA busy and stop-error formats and IPC3 trace-filter handler formats, but not the reference's `hda-dmac: ... -> start` or `... -> stop` debug format strings. In local SOF reference revision `5b2974d00`, those sites use `tr_dbg` and are gated by `CONFIG_TRACEV`; absence from the supplied dictionary indicates these specific debug sites cannot be enabled by changing a runtime filter alone, assuming the LDC matches the firmware.

The reference IPC3 supports `SOF_IPC_TRACE_FILTER_UPDATE`. A temporary host probe requested verbose level 4 for the LDC's `hda-dma` UUID address `0x1fffa6f0`. Firmware returned success for the filter request on the three tested attempts, but there is no filter-level readback and the sampled window remained unchanged with only `dma-trace` underruns. The request's success does not prove that the absent start/stop sites exist or were observed. The probe was removed and the driver rebuilt and reloaded; the firmware filter was not retained as a permanent driver setting.

### Stop and GEN

In the local IPC3 reference, DAI `COMP_TRIGGER_STOP` invokes `dma_stop()`, which dispatches link DMA to `hda_dma_link_stop()`. Unless delayed stop is enabled, it calls `hda_dma_stop_common()`, which clears `DGCS_GEN` and then sets channel status to PREPARE. If two-step stop was configured, link stop defers the operation and `DAI_CONFIG(HW_FREE)` calls `dma_stop_delayed()`, which reaches the same common function. On the delayed path the common function checks `DGCS_GBUSY` after clearing GEN and can return `-EBUSY` before setting PREPARE. The host currently sends HW_PARAMS without the two-step-stop flag; correspondence of the reference to the running firmware is unverified.

Host logs show accepted `TRIG_STOP`, `DAI_CONFIG(HW_FREE)`, and `PCM_FREE`, but neither the early nor the stop snapshots show a firmware HDA stop message, and no DGCS readback is available. These acknowledgments cannot prove that `hda_dma_stop_common()` ran or that GEN cleared. No host access to the DSP-internal DGCS register was attempted.

### Status Summary

- **Early trace:** failed PPLC polls yielded recurring underrun entries only; paired early and stop windows were identical. A separate, unattributed successful PCM start yielded an all-zero window. No confirmed successful S32 playback trace was obtained.
- **Trace level:** firmware accepted a targeted `hda-dma` verbose-filter request, but its effective level was not read back. The supplied LDC lacks the reference start/stop debug formats, so runtime filtering cannot recover those specific sites if the dictionary matches the firmware.
- **Conclusion:** the sampled window is non-discriminating and the needed start/stop log sites appear unavailable in this dictionary. The evidence cannot distinguish overwritten/stale trace data from other trace-collection limitations, and it does not establish a stop-path or GEN fault. Confirming the path requires a verified matching firmware/dictionary with start/stop instrumentation and a reliable, per-attempt trace transport; no playback format or DGCS cause is established.
