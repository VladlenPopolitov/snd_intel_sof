# SOF Driver Tests

Run the tests on FreeBSD with the SOF driver and firmware already loaded, the SOF PCM registered as `/dev/dsp0`, and `/dev/mixer0` available. Python 3 and the FreeBSD `mixer`, `dmesg`, `vmstat`, `sysctl`, and `fstat` utilities are required. Stop other audio applications first: the preflight rejects an already-open `/dev/dsp0` when `fstat` reports it in use.

For raw firmware, install matching IPC3 `sof-tgl.ri` and `sof-hda-generic-2ch.tplg` in `/boot/firmware/` and load the driver after root is mounted; see [USER_GUIDE.md](USER_GUIDE.md). Registered firmware(9) images take precedence over raw files. To confirm the source used by a particular run, enable `bootverbose` or `hw.snd_intel_sof.debug >= 1` before loading and inspect the driver's `loaded ... from` messages in `dmesg` and check `kldstat`; the smoke test itself does not distinguish the two loading paths.

```sh
make test
make test-stress
```

`make test` runs the smoke suite. `make test-stress` runs smoke first, then the stress suite with an idle device-only `devctl suspend pcm0` / `devctl resume pcm0` cycle. To run stress without that cycle:

```sh
python3 tests/run_tests.py --mode stress
```

The optional suspend test uses `devctl` directly as root or `sudo -n devctl` otherwise. It is reported as skipped if `devctl` or noninteractive sudo is unavailable. It is **not** a whole-system sleep/wake test. Suspend/resume changes the live device and can interrupt other users; run it only when the device is dedicated to testing.

## Checks

- Preflight checks SOF playback/capture registration and negotiates S32_LE, stereo, 48 kHz on each direction. The device check is also a fallback on systems where `kldstat -q -m snd_intel_sof` does not match the module name.
- Smoke changes master volume, verifies the speaker-pin mute log when `hw.snd_intel_sof.debug >= 2`, and runs an in-memory two-second 440 Hz full-duplex stream. It requires playback to complete in 1.8-3.0 seconds and capture to return 768,000 bytes with RMS greater than 0.00005. Mute readback is explicitly skipped below debug level 2.
- Stress performs 25 playback and 25 capture open/start/reset-or-close cycles with randomized 3-7 ms pauses, then 15 concurrent capture, playback-burst and mixer-thrash iterations. It runs a one-second duplex test after the optional device suspend and a final two-second duplex check.
- A monitor samples `dmesg` during the run and fails on configured error patterns or if log wrapping prevents a reliable boundary. `vmstat -m` `devbuf` is compared before and after; growth over the larger of 128 allocations or 10% of baseline, or 1 MiB or 10% of baseline bytes, fails the test.

Workers have timeouts and are killed as a process group on timeout or interruption. The runner creates no temporary audio files. On completion or handled failure, it attempts to restore `vol`, `pcm`, `mic`, and `rec` to **0.75**, not their prior values. A restoration failure makes the suite fail. An uninterruptible kernel hang or forced process kill can prevent cleanup; check mixer levels and device state after an interrupted run.

These are regression checks, not proof of audible quality, race freedom, or the absence of leaks. A nonzero RMS may be noise; timing includes device and close overhead. `devbuf` is system-wide and a single before/after delta cannot prove unbounded growth or attribute changes to this driver. Concurrent unrelated kernel messages can fail the log check. Repeat tests under controlled conditions and use WITNESS and longer-term memory measurements for deeper investigation.

## Last Run

On 2026-12-28, `make test` passed with a 2.573-second playback and 768,000 captured bytes. `make test-stress` passed all 50 reset/close cycles, 15 duplex/mixer iterations, the device-only suspend/resume check and final duplex check. The final stress playback took 2.573 seconds, capture RMS was `0.00111800`, the kernel monitor saw 3,960 new lines without a monitored error, and `devbuf` allocation and byte deltas were zero. All four mixer controls were restored to 0.75. No full-system suspend or audible verification was performed.