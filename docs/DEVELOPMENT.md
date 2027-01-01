# Development and Debugging

This is an out-of-tree experimental FreeBSD kernel module. Build on a system with kernel source and headers matching the running kernel. Firmware and topology are obtained separately as described in the [User Guide](USER_GUIDE.md).

## Source Layout

- `sof_pci.c`: PCI matching, BAR and interrupt resources, attach/detach and device suspend/resume.
- `sof_dsp.c`: cAVS boot, host and link DMA setup, IPC stream lifecycle and power transitions.
- `sof_ipc.c`: IPC3 transport, topology parsing, pipeline and component setup.
- `sof_hda_codec.c`: HDA CORB/RIRB codec verbs, speaker routing, DAC gain and pin mute.
- `sof_pcm.c`: sound(4) channels, poll callouts, PCM/mixer operations and quiescence.
- `firmware/Makefile`: optionally builds `sof_fw_bundle.ko` from external IPC3 firmware and topology inputs. The driver also accepts raw files under `/boot/firmware/` after root is mounted.

## Boot and IPC3

The cAVS 2.5 path resets HDA, powers and resets DSP core 0, sets up a host DMA stream for the ROM firmware loader, transfers the selected firmware payload, and waits for `FW_READY`. It reads and validates mailbox/window information from the firmware-ready data, with driver-specific fallbacks where necessary. IPC3 requests are written to the firmware inbox/host mailbox and submitted through the host-to-DSP doorbell; replies are read from the validated host-side reply mailbox after completion. DSP-originated notifications use the opposite doorbell/outbox direction. Refer to the current source for the register names and offsets; do not treat a stale SRAM signature as proof of a fresh reply.

Playback link preparation precedes `DAI_CONFIG(HW_PARAMS)`; the tested start sequence is host SD7 RUN, IPC `TRIG_START`, then PPLC RUN. The DSP-internal HDA gateway registers do not have a verified host mapping in this driver. Do not write to them through guessed BAR offsets.

## Build and Tests

```sh
make
make test
make test-stress
```

See [TESTING.md](TESTING.md) for privileges, device-only suspend behavior, mixer restoration, timing assumptions and test limitations. On FreeBSD, `make -B` requests backward-compatible execution; it does not force rebuilding. Use the project's normal clean-build procedure when a fresh module is required, after checking for user-owned generated files.

The IPC4 topology parser records processing-widget byte-control payloads after their 32-byte SOF4 ABI headers, including the header's parameter ID. These are zero-copy pointers: the topology buffer must remain valid and unchanged while the parsed topology is in use. A module can have at most 16 such controls; malformed headers, sizes, and parameter IDs outside the IPC4 8-bit range are rejected. After each processing module is initialized, its controls are sent to firmware before the topology graph is bound and paused. Each payload must fit in the 4 KiB IPC mailbox; fragmented transfers are not supported.

The firmware blob loader tries firmware(9) first and then regular files in `/boot/firmware/` and the Intel SOF subdirectories. It retains the acquired data across device suspend/resume and releases it on teardown. Raw-file access is deferred until the root filesystem is mounted; automatic reprobe after an early failed attach is not implemented. On the tested FreeBSD version, firmware(9) may print module-lookup warnings before successful raw-file fallback even when driver debugging is off; these are emitted by the firmware subsystem.

## Diagnostics

Set `sudo sysctl hw.snd_intel_sof.debug=1` for lifecycle, stream and trace-window diagnostics, or `=2` for periodic polling and codec widget/amp readbacks. Default is `0`. It is also a loader tunable. `boot_verbose="YES"` in `/boot/loader.conf` or `debug.bootverbose=1` enables the driver's attach/probe information but not level-1 or level-2 logs by itself. `sudo sysctl hw.snd.verbose=2` enables additional sound(4) output where supported. Preserve previous values and restore runtime settings after testing. Verbose playback polling and trace windows can generate substantial `dmesg` output.

The driver can dump the BAR4 Window 3 area `0xe0000-0xe03ff`. The `earlywin3[...]` dump prints all 64 16-byte rows immediately after the PPLC poll when `hw.snd_intel_sof.debug` is at least 1. It is not necessarily a live, complete trace stream: earlier experiments found all-zero or unchanged windows. Capture and reconstruct one complete dump before decoding. For example, with a matching `sof-tgl.ldc`:

```sh
work=$(mktemp -d /tmp/sof-trace.XXXXXXXX)
dmesg > "$work/kernel.log"
python3 - "$work/kernel.log" "$work/trace.bin" <<'PY'
import re, struct, sys
rows = {}
for line in open(sys.argv[1], encoding="utf-8", errors="replace"):
    if "playback early trace begin:" in line:
        rows = {}
    match = re.search(r"earlywin3\[0x([0-9a-f]+)\]:\s+([0-9a-f]{8})\s+([0-9a-f]{8})\s+([0-9a-f]{8})\s+([0-9a-f]{8})", line, re.I)
    if match:
        rows[int(match[1], 16)] = struct.pack("<4I", *(int(x, 16) for x in match.groups()[1:]))
if sorted(rows) != list(range(0, 0x400, 16)):
    raise SystemExit("incomplete trace window")
with open(sys.argv[2], "wb") as output:
    output.write(b"".join(rows[offset] for offset in sorted(rows)))
PY
sof-logger -n -l /path/to/matching/sof-tgl.ldc -i "$work/trace.bin"
```

Remove the temporary directory after preserving any needed results. `sof-logger -n` skips firmware/dictionary checksum verification; use a dictionary from the matching firmware build and treat decoded messages as tentative if that match cannot be verified. No trace entry is not proof that the corresponding firmware path did not execute.

## Upstream Preparation

Follow style(9), preserve third-party notices and firmware licensing, and run tests on a WITNESS-enabled diagnostic kernel when available. Check lock ordering and callout/PCM lifetime across STOP, detach and suspend; ordinary successful playback does not prove race freedom. Ports or base submission requires review of licensing, firmware distribution, hardware coverage, kernel APIs and a real system sleep/wake cycle. The historical [debug notes](DEBUG.md) and [reports](reports/) describe earlier experiments, not necessarily current behavior.