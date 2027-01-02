# Intel SOF Audio for FreeBSD (`snd_intel_sof`)

**Enables built-in digital microphones (DMIC), internal speakers, and 3.5 mm headset audio on supported Intel laptops running FreeBSD.**

Current version: **0.2.0**

*An experimental FreeBSD kernel driver for Intel Sound Open Firmware (SOF) IPC3 and IPC4 audio controllers.* Tiger Lake-LP IPC4 playback, DMIC capture, and 3.5 mm headset microphone switching have been verified on `8086:a0c8`. This is not a FreeBSD base driver or port.

Builds have been checked against FreeBSD 14.4, 15.2 and a 16-CURRENT source snapshot (`__FreeBSD_version` 1600034). Runtime smoke and stress testing have been performed on FreeBSD 14.4/15.2-compatible local builds; 16-CURRENT remains build-only.

## Hardware

| PCI ID | Controller | Status |
| --- | --- | --- |
| `8086:02c8`, `8086:06c8` | Intel Comet Lake-LP/H, cAVS 2.5 | ID support added; firmware/community validation required |
| `8086:34c8` | Intel Ice Lake-LP, cAVS 2.5 | ID support added; firmware/community validation required |
| `8086:4dc8` | Intel Jasper Lake, cAVS 2.5 | ID support added; firmware/community validation required |
| `8086:a0c8`, `8086:43c8` | Intel Tiger Lake-LP/H, cAVS 2.5 | Tiger Lake-LP `8086:a0c8` playback, capture, and suspend/resume verified |
| `8086:51c8`, `8086:51cc`, `8086:54c8` | Intel Alder Lake-P/M/N, cAVS 2.5 | ID support added; firmware/community validation required |
| `8086:51ca`, `8086:7a50` | Intel Raptor Lake-P/S, cAVS 2.5 | ID support added; firmware/community validation required |
| `8086:7e28` | Intel Meteor Lake, ACE 1.0 | IPC4 default; attach declined pending ACE boot/IPC implementation and hardware validation |
| `8086:7728`, `8086:ae28` | Intel Arrow Lake-S / Arrow Lake | IPC4 default; `ae28` mapping unverified upstream; attach declined pending implementation |
| `8086:a828` | Intel Lunar Lake, ACE 2.0 | IPC4 default; attach declined pending ACE boot/IPC implementation and hardware validation |
| `8086:e428` | Intel Panther Lake, ACE 3.0 | IPC4 default; attach declined pending ACE boot/IPC implementation and hardware validation |

## Features

- Full-duplex playback and DMIC capture, with a fixed 48 kHz stereo S32_LE hardware PCM format. FreeBSD sound(4) virtual channels can convert application formats.
- Hardware DMIC and headset capture PGA gain/mute through `mixer mic` and `mixer rec`; `0.00` mutes capture.
- Automatic ACPI NHLT DMIC topology selection for advertised 1-, 2-, and 4-channel formats, with ordered missing-file fallback and unconditional `dmesg` retry notices. The 1- and 4-channel paths remain unverified on hardware.
- Analog speaker and 3.5 mm headphone routing with unsolicited jack-sense switching. A supported TRRS headset microphone is selected automatically when detected; `hw.snd_intel_sof.headset_mic` can select automatic (`-1`), internal DMIC (`0`), or headset (`1`, when plugged in). Headset capture has been tested on ALC255; ALC287 and 3-pole versus 4-pole discrimination remain unverified. Headset capture requires 48 kHz stereo S32_LE PCM; other DMIC formats continue to use the internal microphone.
- iDisplay auxiliary codec RIRB timeouts are isolated during probe/resume so an unpowered codec does not fail an otherwise usable primary route.
- PCI device suspend/resume with firmware and codec reinitialization.
- SOF IPC4 protocol support in `sof_ipc4.c`; verified on Tiger Lake-LP for playback, DMIC capture, and headset microphone switching. IPC4 files are loaded from `/boot/firmware/ipc4/`.
- FreeBSD rc.d service for boot-time and runtime driver handoff.
- Automated smoke and stress checks via `make test` and `make test-stress`.

## Roadmap

- **0.1.0:** Tiger Lake-LP IPC3 full-duplex playback/capture, ALC255 DAC volume/speaker mute, raw `/boot/firmware/` loading, and smoke/stress tests.
- **0.1.1:** 3.5 mm headphone output and unsolicited jack-sense switching.
- **0.1.2:** Hardware DMIC PGA gain/mute, iDisplay RIRB resume resilience, expanded 11-ID cAVS 2.x IPC3 support, and post-mount persistent boot handoff.
- **0.1.3:** Automatic NHLT DMIC channel detection and ordered missing-file fallback across advertised formats, with unconditional `dmesg` retry notices.
- **0.1.4:** TRRS headset microphone capture, active capture source switching, and mirrored capture gain/mute on the tested ALC255 system.
- **0.1.5:** Installable rc.d service for boot-time and runtime driver handoff.
- **0.2.0 (current):** IPC4 support on verified Tiger Lake-LP, per-chip default IPC selection, and ACE generation/PCI ID recognition. ACE attach remains disabled until its generation-specific power, ROM, and IPC transport is implemented and validated.
- **0.3.0 (planned):** ACE boot/IPC implementation beginning with a hardware-validated Meteor Lake target, plus additional platform validation.

## Quick Start

Install FreeBSD kernel headers/source matching the running kernel, Python 3 for the tests, and `ossplay`/`ossrecord` from the `oss` package (only for tests). Obtain the tested matching **IPC3** files from the pinned release:

```sh
git clone --depth 1 --branch v2026.09.2 https://github.com/thesofproject/sof-bin
sudo mkdir -p /boot/firmware/ipc3
# firmware for Intel Tiger Lake and 2-channel microphone
sudo cp sof-bin/v2.2.x/sof-v2.2/intel-signed/sof-tgl.ri /boot/firmware/ipc3
sudo cp sof-bin/v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-2ch.tplg /boot/firmware/ipc3
make
sudo make install
sudo sysrc snd_intel_sof_enable="YES"
sudo service snd_intel_sof start
service snd_intel_sof status
cat /dev/sndstat
```

To try **IPC4** on verified Tiger Lake-LP hardware, copy matching IPC4 files from a `v2.12.x` `sof-bin` release into `/boot/firmware/ipc4/` and set `snd_intel_sof_ipc="ipc4"`:

```sh
sudo mkdir -p /boot/firmware/ipc4
sudo cp sof-bin/v2.12.x/sof-ipc4/intel-signed/sof-tgl.ri /boot/firmware/ipc4/
sudo cp sof-bin/v2.12.x/sof-ipc4-tplg/sof-hda-generic-2ch.tplg /boot/firmware/ipc4/
sudo sysrc snd_intel_sof_ipc="ipc4"
sudo service snd_intel_sof restart
```

Use `sudo service snd_intel_sof stop` to return the controller to `snd_hda`. The rc.conf variables `snd_intel_sof_fw`, `snd_intel_sof_tplg`, `snd_intel_sof_headset_mic`, and `snd_intel_sof_debug` are optional; see the [User Guide](docs/USER_GUIDE.md). Review firmware license and redistribution terms before installing.

The loader tunable `hw.snd_intel_sof.ipc` accepts `auto`, `ipc3`, or `ipc4`; `auto` selects IPC3 for cAVS and IPC4 for ACE descriptors. IPC4 firmware and topology files are searched under `/boot/firmware/ipc4/`. Tiger Lake-LP IPC4 playback, DMIC capture, and 3.5 mm headset microphone switching are verified. ACE PCI IDs currently default to IPC4 but are declined at probe until ACE-specific power, ROM boot, and IPC transport support is implemented. Set `snd_intel_sof_ipc` in `rc.conf` to configure the loader tunable through the service.

## Documentation

- [Manual page draft](snd_intel_sof.4.md)
- [User Guide](docs/USER_GUIDE.md)
- [DMIC Topology Selection](docs/DMIC_TOPOLOGY.md)
- [Developer Guide](docs/DEVELOPMENT.md)
- [Testing Guide](docs/TESTING.md)
- [Historical diagnostics](docs/reports/)

## License and Release Notes

Copyright (c) 2026 Vladlen Popolitov. The project is distributed under the [BSD-2-Clause](LICENSE) license. The SOF headers under `vendor/ipc/`, `vendor/ipc3/`, `vendor/ipc4/`, and `vendor/module/` retain their upstream BSD-3-Clause notices from revision `b40b22c8d`; the ACE mailbox header is retained under `vendor/ipc4/ace/`. `vendor/ipc/compress_params.h` retains its separate upstream license. Vendored notices are not replaced by the project license; other third-party files and firmware retain their own licenses.
