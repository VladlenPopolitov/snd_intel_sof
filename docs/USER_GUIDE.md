# User Guide

This experimental driver has been tested on one FreeBSD amd64 Tiger Lake-LP system (`8086:a0c8`) with an ALC255 speaker path. Results on other hardware are not established. Device units and PCI addresses below are examples; check your machine before changing a driver binding.

## Prerequisites

Use FreeBSD kernel source and build tools matching the running kernel. Install Python 3 for the test suite and the OSS utilities if needed:

```sh
sudo pkg install python3 oss
pciconf -lv | grep -A 4 -B 1 -i audio
```

Identify the actual PCI controller, current driver, and PCM unit using `pciconf -lv`, `devinfo -rv`, and `cat /dev/sndstat`. The examples below use `pci0:0:31:3`, `hdac0`, and `pcm0`; they are not universal.


## Firmware Files by CPU Model

Download an official [sof-bin release](https://github.com/thesofproject/sof-bin/releases) and review its firmware license. The tested Tiger Lake IPC3 files came from `sof-bin-2026.09.2`. Other releases, signatures, topology versions, machines, and CPU variants need separate validation. Do not mix IPC3 and IPC4 firmware/topologies.

| Intel platform | SOF IPC / example firmware | Example sof-bin branch observed | This driver |
| --- | --- | --- | --- |
| Comet Lake | IPC3; `sof-cml.ri` exists in IPC3 Zephyr builds | `v2.2.x` | PCI IDs not implemented; untested |
| Ice Lake | IPC3; `sof-icl.ri` | `v2.2.x` | PCI IDs not implemented; untested |
| Jasper Lake | IPC3; `sof-jsl.ri` | `v2.2.x` | PCI IDs not implemented; untested |
| Tiger Lake | IPC3 `sof-tgl.ri`; IPC4 builds also exist | `v2.2.x` IPC3; `v2.5.x` IPC4; tested release `2026.09.2` | Tiger Lake-LP `8086:a0c8` tested with IPC3 |
| Alder Lake | IPC3 `sof-adl.ri`; IPC4 builds also exist | `v2.2.x` IPC3; `v2.5.x` IPC4 | `8086:51c8` listed in source, untested |
| Raptor Lake | IPC3/IPC4 release packaging varies; verify platform alias and firmware | `v2.2.x` topology; `v2.5.x` firmware | `8086:51ca` listed in source, untested |
| Meteor Lake | IPC4 `sof-mtl.ri` | `v2.7.x` and later branches | IPC4 unsupported |
| Arrow Lake | IPC4 topology available; firmware alias depends on platform/release | `v2.14.x` topology | IPC4 unsupported |
| Lunar Lake | IPC4 `sof-lnl.ri` | `v2.10.x` and later branches | IPC4 unsupported |
| Panther Lake | IPC4 `sof-ptl.ri` | `v2.13.x` and later branches | IPC4 unsupported |

These are examples found in a local sof-bin checkout, not a complete upstream compatibility list or minimum-version guarantee. This driver is IPC3-only and currently parses a specific HDA/DMIC topology. A firmware filename alone does not establish hardware support; use upstream release notes and the platform's matching topology.

For the tested Tiger Lake setup, after extracting the archive:

```sh
SOF_BIN_DIR=/path/to/extracted/sof-bin-release
sudo mkdir -p /boot/firmware
sudo cp "$SOF_BIN_DIR/sof/sof-tgl.ri" /boot/firmware/
sudo cp "$SOF_BIN_DIR/sof-tplg/sof-hda-generic-2ch.tplg" /boot/firmware/
make
```

If the destination files already exist, compare them before replacing them. The driver first requests the base name through firmware(9); if unavailable, it reads `/boot/firmware/<name>.ri` or `.tplg`, then `/boot/firmware/intel/sof/<name>.ri` or `/boot/firmware/intel/sof-tplg/<name>.tplg`. Raw files must be regular files between 1 byte and 16 MiB. Tunable overrides are simple base names without paths or extensions.

An optional legacy bundle may be built by copying the same files into `firmware/` and running `make -C firmware`; load `sof_fw_bundle.ko` before the driver. Its registered images take precedence over raw files.


## Temporary Driver Handoff

The SOF module's probe is disabled by default. Set its loader tunable before loading the module. Stop audio applications first; detaching a device interrupts its users.

```sh
sudo kenv hw.snd_intel_sof.enable=1
sudo devctl detach pci0:0:31:3
sudo kldload ./snd_intel_sof.ko
cat /dev/sndstat
```

Replace the PCI address with the verified target. On the development host, detaching the `snd_hda(4)` controller and loading the SOF module caused a fresh probe. If the SOF module is already loaded, unloading/reloading it may be needed after detaching, provided it has no users. `devctl set driver` can force a driver binding, for example `sudo devctl set driver -f pci0:0:31:3 pcm`; `-f` detaches the existing driver. The SOF driver declares the newbus driver name `pcm`, which is not unique to this project, so verify the actual binding in `devinfo -rv` and `/dev/sndstat` rather than assuming this command selects SOF. Consult devctl(8) and retain a way to restore the prior driver.

## Persistent Setup

Install the locally built driver in an appropriate kernel module directory and run `kldxref` for that directory. The raw-file path requires the root filesystem to be mounted before driver attach. For example, after installing the driver in `/boot/modules`:

```conf
# /boot/loader.conf
hw.snd_intel_sof.enable="1"
hint.hdac.0.disabled="1"
```

```conf
# /etc/rc.conf: merge with existing entries
kld_list="snd_intel_sof"
```

`snd_intel_sof_load="YES"` in `/boot/loader.conf` loads the driver early, but raw files are unavailable to this driver before root is mounted and automatic deferred reprobe is not implemented. Do not rely on that setting alone for raw firmware. If early loading is required, preload a compatible firmware(9) module before the driver; verify the boot sequence on the target system.

Use `hint.hdac.0.disabled` only after verifying that `hdac0` is the competing controller on your machine; the unit number may differ. The setting is an early-boot, machine-specific handoff and can disable audio on that controller. If `snd_hda` is a loadable module, `devmatch_blocklist="snd_hda"` in `/etc/rc.conf` can prevent devmatch from automatically loading it. This blocklist does **not** disable a driver already built into the kernel or explicitly loaded by another mechanism. Preserve any existing `kld_list` and `devmatch_blocklist` entries. Reboot and confirm attachment; the example settings have not been verified on every FreeBSD configuration.

## Using Audio

```sh
cat /dev/sndstat
mixer -f /dev/mixer0
mixer -f /dev/mixer0 vol=0.75
ossplay -d /dev/dsp0 example.wav
ossrecord -d/dev/dsp0 -c2 -s48000 -t3 capture.wav
```

The tested `mixer` uses normalized values between `0.0` and `1.0`. `vol` controls the detected DAC and speaker-pin mute; `pcm` is software volume. Microphone and recording-level controls are not yet hardware gain controls. The hardware PCM format is fixed at stereo S32_LE, 48 kHz; sound(4) virtual channels may convert application formats. Use the actual PCM unit reported by `/dev/sndstat`.

Device-only suspend/resume has been tested, but whole-system sleep/wake, jack auto-switching and audible continuity across suspend are not established. See the [Testing Guide](TESTING.md) and [manual draft](../snd_intel_sof.4.md).
