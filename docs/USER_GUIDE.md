# User Guide

This experimental driver has been tested on one FreeBSD amd64 Tiger Lake-LP system (`8086:a0c8`) with an ALC255 speaker path. Results on other hardware are not established. Device units and PCI addresses below are examples; check your machine before changing a driver binding.

## Prerequisites

Use FreeBSD kernel source and build tools matching the running kernel. Install Python 3 for the test suite and the OSS utilities if needed:

The driver has been compiled against FreeBSD 14.4, 15.2 and a 16-CURRENT source snapshot (`__FreeBSD_version` 1600034). Playback and capture smoke tests were run on FreeBSD 14.4; FreeBSD 15.2 runtime verification on Tiger Lake-LP with Realtek ALC255 and ALC287/ALC3306 has been reported. Runtime operation on 16-CURRENT remains unverified. Build against the source matching your running kernel.

```sh
sudo pkg install python3 oss
pciconf -lv | grep -A 4 -B 1 -i audio
```

Identify the actual PCI controller, current driver, and PCM unit using `pciconf -lv`, `devinfo -rv`, and `cat /dev/sndstat`. The examples below use `pci0:0:31:3`, `hdac0`, and `pcm0`; they are not universal.


## Firmware Files by CPU Model

Download an official [sof-bin release](https://github.com/thesofproject/sof-bin/releases) and review its firmware license. The tested Tiger Lake IPC3 files came from `sof-bin-2026.09.2`. Other releases, signatures, topology versions, machines, and CPU variants need separate validation. Do not mix IPC3 and IPC4 firmware/topologies.


| Intel Platform | PCI ID(s) | Firmware (`sof-bin` path & branch) | Topology (`sof-bin` path & branch) | IPC Protocol | Driver Status |
|---|---|---|---|---|---|
| **Comet Lake** | `8086:02c8`, `8086:06c8` | `sof/sof-cml.ri` (`v2.2.x`) | `sof-tplg/sof-hda-generic-2ch.tplg` (`v2.2.x` / `v2.15.x`) | IPC3 | PCI ID not in table yet; untested |
| **Ice Lake** | `8086:34c8` | `sof/sof-icl.ri` (`v2.2.x`) | `sof-tplg/sof-hda-generic-2ch.tplg` (`v2.2.x` / `v2.15.x`) | IPC3 | PCI ID not in table yet; untested |
| **Jasper Lake** | `8086:4dc8` | `sof/sof-jsl.ri` (`v2.2.x`) | `sof-tplg/sof-hda-generic-2ch.tplg` (`v2.2.x` / `v2.15.x`) | IPC3 | PCI ID not in table yet; untested |
| **Tiger Lake** | `8086:a0c8` (`LP`), `8086:43c8` (`H`) | `sof/sof-tgl.ri` (`v2.2.x`) | `sof-tplg/sof-hda-generic-2ch.tplg` (`v2.15.1` in `2026.09.2`) | **IPC3** *(IPC4 also exists)* | **Tiger Lake-LP `8086:a0c8` tested & verified** |
| **Alder Lake** | `8086:51c8`, `8086:51cc`, `8086:54c8` | `sof/sof-adl.ri` (`v2.2.x`) | `sof-tplg/sof-hda-generic-2ch.tplg` (`v2.2.x` / `v2.15.x`) | **IPC3** *(IPC4 also exists)* | `8086:51c8` in PCI table; untested |
| **Raptor Lake** | `8086:51ca`, `8086:7a50` | `sof/sof-rpl.ri` (`v2.2.x`) | `sof-tplg/sof-hda-generic-2ch.tplg` (`v2.2.x` / `v2.15.x`) | **IPC3** *(IPC4 also exists)* | `8086:51ca` in PCI table; untested |
| **Meteor Lake** | `8086:7e28` | `sof-ipc4/mtl/sof-mtl.ri` (`v2.7.x+`) | `sof-ipc4-tplg/sof-hda-generic-2ch.tplg` (`v2.15.x`) | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |
| **Arrow Lake** | `8086:7728`, `8086:ae28` | `sof-ipc4/arl/sof-arl.ri` (`v2.12.x+`) | `sof-ipc4-tplg/sof-hda-generic-2ch.tplg` (`v2.14.x+`) | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |
| **Lunar Lake** | `8086:a828` | `sof-ipc4/lnl/sof-lnl.ri` (`v2.10.x+`) | `sof-ipc4-tplg/sof-hda-generic-2ch.tplg` (`v2.15.x`) | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |
| **Panther Lake** | `8086:e428` | `sof-ipc4/ptl/sof-ptl.ri` (`v2.13.x+`) | `sof-ipc4-tplg/sof-hda-generic-2ch.tplg` (`v2.15.x`) | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |


Or this table:
| Intel Platform | PCI ID(s) | Cloned `sof-bin` Firmware Path | Cloned `sof-bin` Topology Path | IPC Protocol | Driver Status |
|---|---|---|---|---|---|
| **Comet Lake** | `8086:02c8`, `8086:06c8` | `v2.2.x/sof-v2.2/intel-signed/sof-cml.ri` | `v2.15.x/sof-ipc4-tplg-v2.15/sof-hda-generic-2ch.tplg` | IPC3 | PCI ID not in table yet; untested |
| **Ice Lake** | `8086:34c8` | `v2.2.x/sof-v2.2/intel-signed/sof-icl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15/sof-hda-generic-2ch.tplg` | IPC3 | PCI ID not in table yet; untested |
| **Jasper Lake** | `8086:4dc8` | `v2.2.x/sof-v2.2/intel-signed/sof-jsl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15/sof-hda-generic-2ch.tplg` | IPC3 | PCI ID not in table yet; untested |
| **Tiger Lake** | `8086:a0c8` (`LP`), `8086:43c8` (`H`) | `v2.2.x/sof-v2.2/intel-signed/sof-tgl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15/sof-hda-generic-2ch.tplg` | **IPC3** *(IPC4 also exists)* | **Tiger Lake-LP `8086:a0c8` tested & verified** |
| **Alder Lake** | `8086:51c8`, `8086:51cc`, `8086:54c8` | `v2.2.x/sof-v2.2/intel-signed/sof-adl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15/sof-hda-generic-2ch.tplg` | **IPC3** *(IPC4 also exists)* | `8086:51c8` in PCI table; untested |
| **Raptor Lake** | `8086:51ca`, `8086:7a50` | `v2.2.x/sof-v2.2/intel-signed/sof-rpl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15/sof-hda-generic-2ch.tplg` | **IPC3** *(IPC4 also exists)* | `8086:51ca` in PCI table; untested |
| **Meteor Lake** | `8086:7e28` | `v2.15.x/sof-ipc4-v2.15/mtl/intel-signed/sof-mtl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-2ch.tplg` | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |
| **Arrow Lake** | `8086:7728`, `8086:ae28` | `v2.15.x/sof-ipc4-v2.15/arl/intel-signed/sof-arl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-2ch.tplg` | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |
| **Lunar Lake** | `8086:a828` | `v2.15.x/sof-ipc4-v2.15/lnl/intel-signed/sof-lnl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-2ch.tplg` | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |
| **Panther Lake** | `8086:e428` | `v2.15.x/sof-ipc4-v2.15/ptl/intel-signed/sof-ptl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-2ch.tplg` | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |


### Topology description

Each part of the filename `sof-hda-generic-2ch.tplg` tells the SOF driver what hardware layout is inside that topology binary:

* **sof**: Sound Open Firmware binary topology file (.tplg), which defines the DSP's internal audio pipelines, buffers, volume blocks, and hardware interfaces.

* **hda**: Configured for laptops that use a standard High Definition Audio (HDA) analog codec chip (such as Realtek ALC255/ALC256/ALC295) connected over the Intel HDA serial link for speaker and headphone output—rather than I2S/SSP or SoundWire smart amplifiers.

* **generic**: Works with any standard HDA codec across laptop vendors without requiring a model-specific DSP graph (unlike specialized topologies such as sof-tgl-rt711-rt1308.tplg or sof-adl-cs42l43.tplg).

* **2ch**: Configures the internal digital microphone (DMIC) capture pipeline for a 2-channel (stereo) microphone array (two physical PDM microphones on the laptop lid/bezel). Laptops with a 4-microphone array use sof-hda-generic-4ch.tplg, and single-microphone laptops use sof-hda-generic-1ch.tplg.

(Note: Make sure to copy `sof-hda-generic-2ch.tplg` from `sof-tplg/` rather than `sof-ipc4-tplg/`, because `sof-ipc4-tplg/` contains `IPC4` module blobs whereas `sof-tplg/` contains the `IPC3` topology used by your driver.)

Check for an NHLT table with `acpidump -t | grep -i NHLT` when investigating the platform's microphone configuration. This checks only for the table; it does not identify the microphone count. Consult the decoded platform information and matching SOF topology documentation before choosing `sof-hda-generic-2ch.tplg` or `sof-hda-generic-4ch.tplg`. The 4-channel topology has not been validated by this project.

### Example of the Firmware Install

These are examples found in a local sof-bin checkout, not a complete upstream compatibility list or minimum-version guarantee. This driver is IPC3-only and currently parses a specific HDA/DMIC topology. A firmware filename alone does not establish hardware support; use upstream release notes and the platform's matching topology.

For the tested Tiger Lake setup, after extracting the archive:

```sh
git clone --depth 1 https://github.com/thesofproject/sof-bin
sudo mkdir -p /boot/firmware
sudo cp sof-bin/v2.2.x/sof-v2.2/intel-signed/sof-tgl.ri /boot/firmware/
sudo cp sof-bin/v2.15.x/sof-ipc4-tplg-v2.15/sof-hda-generic-2ch.tplg /boot/firmware/
make
```

If the destination files already exist, compare them before replacing them. The driver first requests the base name through firmware(9); if unavailable, it reads `/boot/firmware/<name>.ri` or `.tplg`, then `/boot/firmware/intel/sof/<name>.ri` or `/boot/firmware/intel/sof-tplg/<name>.tplg`. Raw files must be regular files between 1 byte and 16 MiB. Tunable overrides are simple base names without paths or extensions.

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

The tested `mixer` uses normalized values between `0.0` and `1.0`. On supported jack-sense hardware, 3.5 mm analog headphones switch automatically with the speakers on plug/unplug; `vol=0.00` mutes whichever output is active. `vol` controls the detected DAC and output mute; `pcm` is software volume. Microphone and recording-level controls are not yet hardware gain controls. The hardware PCM format is fixed at stereo S32_LE, 48 kHz; sound(4) virtual channels may convert application formats. Use the actual PCM unit reported by `/dev/sndstat`.

Headphone playback has been heard on the tested ALC255 system; a physical plug/unplug switching test remains outstanding in the local test session. Device-only suspend/resume has been tested, but whole-system sleep/wake and audible continuity across suspend are not established. See the [Testing Guide](TESTING.md) and [manual draft](../snd_intel_sof.4.md).
