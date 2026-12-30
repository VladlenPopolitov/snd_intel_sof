# Intel SOF Audio for FreeBSD

# Intel SOF Audio for FreeBSD (`snd_intel_sof`)

**Enables built-in digital microphones (DMIC), internal speakers, and 3.5 mm headphones on modern Intel laptops running FreeBSD where the standard `snd_hda(4)` driver has no microphone support.**

Current version: **0.1.1** 

*An experimental FreeBSD kernel driver for Intel Sound Open Firmware (SOF) IPC3 audio controllers.* The current development and test target is Tiger Lake-LP with an internal DMIC and an ALC255 speaker path. This is not a FreeBSD base driver or port yet.

Builds have been checked against FreeBSD 14.4, 15.2 and a 16-CURRENT source snapshot (`__FreeBSD_version` 1600034). Playback and capture smoke tests were run on FreeBSD 14.4. FreeBSD 15.2 runtime verification on Tiger Lake-LP with Realtek ALC255 and ALC287/ALC3306 has been reported; 16-CURRENT is build-only.

## Hardware

| PCI ID | Controller | Status |
| --- | --- | --- |
| `8086:a0c8` | Intel Tiger Lake-LP, cAVS 2.5 | Development target; playback and capture tested on one system |
| `8086:51c8`, `8086:51ca` | Alder Lake-P, Raptor Lake-P | IDs exist in the source; not validated, and their firmware is not included in the supplied bundle |

## Features

- Full-duplex playback and DMIC capture, with a fixed 48 kHz stereo S32_LE hardware PCM format. FreeBSD sound(4) virtual channels can convert application formats.
- Analog speaker and 3.5 mm headphone routing with automatic unsolicited jack-sense switching (`GET_PIN_SENSE` / `SET_UNSOLICITED_ENABLE`), DAC master gain and active-output mute. Headphone playback has been heard on ALC255; physical plug/unplug switching has not yet been verified in the local test session. Other codec routes are not guaranteed.
- PCI device suspend/resume with firmware and codec reinitialization. Device-only cycles have been tested; whole-system sleep/wake and active-stream continuity remain unverified.
- Automated smoke and stress checks via `make test` and `make test-stress`.

## Roadmap

- **0.1.0:** Tiger Lake-LP (`8086:a0c8`) IPC3 full-duplex playback and DMIC capture, ALC255 DAC volume and speaker pin mute, raw `/boot/firmware/` loading, PCI suspend/resume, and smoke/stress tests.
- **0.1.1 (current):** 3.5 mm headphone output and unsolicited jack-sense speaker/headphone switching; reported FreeBSD 15.2 runtime verification on Tiger Lake-LP (`8086:a0c8`) with Realtek ALC255 and ALC287/ALC3306.
- **0.2.0 (planned):** Hardware DMIC PGA gain through `mixer mic`/`rec`, whole-system ACPI S3 sleep/wake validation, Intel iDisplay HDMI/DisplayPort output (`iDisp1`-`iDisp3`), and hardware verification on Alder Lake-P (`8086:51c8`) and Raptor Lake-P (`8086:51ca`).
- **1.0.0 (planned):** SOF IPC4 protocol support (`sof_ipc4`) and Intel ACE support for Meteor Lake, Arrow Lake, Lunar Lake and Panther Lake.

## Quick Start

Install FreeBSD kernel headers/source matching the running kernel, Python 3 for the tests, and `ossplay`/`ossrecord` from the `oss` package (only for tests). Obtain matching **IPC3** files from [thesofproject/sof-bin releases](https://github.com/thesofproject/sof-bin/releases), and copy `sof/sof-tgl.ri` and `sof-tplg/sof-hda-generic-2ch.tplg` to `/boot/firmware/`. Review the firmware's license and redistribution terms. Firmware installation is described in [User Guide](docs/USER_GUIDE.md)

```sh
make
sudo mkdir -p /boot/firmware
sudo cp /path/to/sof-bin/sof/sof-tgl.ri /boot/firmware/
sudo cp /path/to/sof-bin/sof-tplg/sof-hda-generic-2ch.tplg /boot/firmware/
sudo kenv hw.snd_intel_sof.enable=1
sudo kldload ./snd_intel_sof.ko
cat /dev/sndstat
```



The enable tunable must be set **before** the driver module loads. Raw-file loading requires a mounted root filesystem; load the driver after mount rather than relying on `snd_intel_sof_load="YES"` alone for early attach. A preloaded firmware(9) module such as `sof_fw_bundle.ko` remains supported and takes precedence. The competing `snd_hda(4)` controller may already own the device; see the [User Guide](docs/USER_GUIDE.md) for handoff and persistent configuration. Device numbers may differ from `/dev/dsp0` and `/dev/mixer0`.

## Documentation

- [Manual page draft](snd_intel_sof.4.md)
- [User Guide](docs/USER_GUIDE.md)
- [Developer Guide](docs/DEVELOPMENT.md)
- [Testing Guide](docs/TESTING.md)
- [Historical diagnostics](docs/reports/)

## License and Release Notes

The project license draft is [BSD-2-Clause](LICENSE). sThe upstream `vendor/ipc/` headers retain their individual BSD-3-Clause notices and are not relicensed by the project license; other third-party files and firmware retain their own licenses.

Firmware and generated build products are ignored for future additions. Existing tracked firmware inputs must also be removed from Git's index before publication; `.gitignore` does not untrack files or remove existing Git history. Check all repository history and redistribution rights before publishing.
