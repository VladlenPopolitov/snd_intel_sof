# User Guide

This experimental driver has been tested on one FreeBSD amd64 Tiger Lake-LP system (`8086:a0c8`) with an ALC255 speaker path. Results on other hardware are not established. Device units and PCI addresses below are examples; check your machine before changing a driver binding.

## Prerequisites

Use FreeBSD kernel source and build tools matching the running kernel. Install Python 3 for the test suite and the OSS utilities if needed (only for the drever development and stress-tests):

The driver has been compiled against FreeBSD 14.4, 15.2 and a 16-CURRENT source snapshot (`__FreeBSD_version` 1600034). Playback and capture smoke tests were run on FreeBSD 14.4; FreeBSD 15.2 runtime verification on Tiger Lake-LP with Realtek ALC255 and ALC287/ALC3306 has been reported. Runtime operation on 16-CURRENT remains unverified. Build against the source matching your running kernel.

```sh
sudo pkg install python3 oss
pciconf -lv | grep -A 4 -B 1 -i audio
```

Identify the actual PCI controller, current driver, and PCM unit using `pciconf -lv`, `devinfo -rv`, and `cat /dev/sndstat`. The examples below use `pci0:0:31:3`, `hdac0`, and `pcm0`; they are not universal.


## Firmware Files by CPU Model

Download an official [sof-bin release](https://github.com/thesofproject/sof-bin/releases) and review its firmware license (commands examples see below). The tested Tiger Lake IPC3 files came from `sof-bin-2026.09.2`. Other releases, signatures, topology versions, machines, and CPU variants need separate validation. Do not mix IPC3 and IPC4 firmware/topologies (it is considered in the table below).


| Intel Platform | PCI ID(s) | Cloned `sof-bin` Firmware Path | Cloned `sof-bin` Topology Path | IPC Protocol | Driver Status |
|---|---|---|---|---|---|
| **Comet Lake** | `8086:02c8`, `8086:06c8` | `v2.2.x/sof-v2.2/intel-signed/sof-cml.ri` | `v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-2ch.tplg` | IPC3 | `8086:02c8`, `8086:06c8` in PCI table; untested  |
| **Ice Lake** | `8086:34c8` | `v2.2.x/sof-v2.2/intel-signed/sof-icl.ri` | `v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-2ch.tplg` | IPC3 | `8086:34c8` in PCI table; untested  |
| **Jasper Lake** | `8086:4dc8` | `v2.2.x/sof-v2.2/intel-signed/sof-jsl.ri` | `v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-2ch.tplg` | IPC3 | `8086:4dc8` in PCI table; untested  |
| **Tiger Lake** | `8086:a0c8` (`LP`), `8086:43c8` (`H`) | `v2.2.x/sof-v2.2/intel-signed/sof-tgl.ri` | `v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-2ch.tplg` | **IPC3** *(IPC4 also exists)* | **Tiger Lake-LP `8086:a0c8` tested & verified** |
| **Alder Lake** | `8086:51c8`, `8086:51cc`, `8086:54c8` | `v2.2.x/sof-v2.2/intel-signed/sof-adl.ri` | `v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-2ch.tplg` | **IPC3** *(IPC4 also exists)* | `8086:51c8` in PCI table; untested |
| **Raptor Lake** | `8086:51ca`, `8086:7a50` | `v2.2.x/sof-v2.2/intel-signed/sof-rpl.ri` | `v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-2ch.tplg` | **IPC3** *(IPC4 also exists)* | `8086:51ca` in PCI table; untested |
| **Meteor Lake** | `8086:7e28` | `v2.15.x/sof-ipc4-v2.15/mtl/intel-signed/sof-mtl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-2ch.tplg` | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |
| **Arrow Lake** | `8086:7728`, `8086:ae28` | `v2.15.x/sof-ipc4-v2.15/arl/intel-signed/sof-arl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-2ch.tplg` | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |
| **Lunar Lake** | `8086:a828` | `v2.15.x/sof-ipc4-v2.15/lnl/intel-signed/sof-lnl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-2ch.tplg` | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |
| **Panther Lake** | `8086:e428` | `v2.15.x/sof-ipc4-v2.15/ptl/intel-signed/sof-ptl.ri` | `v2.15.x/sof-ipc4-tplg-v2.15.1/sof-hda-generic-2ch.tplg` | **IPC4 only** | Unsupported (`v1.0.0` roadmap) |


### Topology description

Each part of the filename `sof-hda-generic-2ch.tplg` tells the SOF driver what hardware layout is inside that topology binary:

* **sof**: Sound Open Firmware binary topology file (.tplg), which defines the DSP's internal audio pipelines, buffers, volume blocks, and hardware interfaces.

* **hda**: Configured for laptops that use a standard High Definition Audio (HDA) analog codec chip (such as Realtek ALC255/ALC256/ALC295) connected over the Intel HDA serial link for speaker and headphone output—rather than I2S/SSP or SoundWire smart amplifiers.

* **generic**: Works with any standard HDA codec across laptop vendors without requiring a model-specific DSP graph (unlike specialized topologies such as sof-tgl-rt711-rt1308.tplg or sof-adl-cs42l43.tplg).

* **2ch**: Configures the internal digital microphone (DMIC) capture pipeline for two channels. Other topology variants include `sof-hda-generic-1ch.tplg` and `sof-hda-generic-4ch.tplg`. Channel count does not necessarily equal the number of physical microphones.

(Note: Make sure to copy `sof-hda-generic-2ch.tplg` from `sof-tplg/` rather than `sof-ipc4-tplg/`, because `sof-ipc4-tplg/` contains `IPC4` module blobs whereas `sof-tplg/` contains the `IPC3` topology used by your driver.)

### Automatic DMIC Topology Selection

See [DMIC topology selection and fallback](DMIC_TOPOLOGY.md) for channel detection, log messages, and manual overrides.

### Example of the Firmware Install

These are examples found in a local sof-bin checkout, not a complete upstream compatibility list or minimum-version guarantee. This driver is IPC3-only and currently parses a specific HDA/DMIC topology. A firmware filename alone does not establish hardware support; use upstream release notes and the platform's matching topology.

For the tested Tiger Lake setup, clone the pinned firmware release and copy the matching IPC3 inputs:

```sh
git clone --depth 1 --branch v2026.09.2 https://github.com/thesofproject/sof-bin
cd sof-bin
sudo mkdir -p /boot/firmware
sudo cp v2.2.x/sof-v2.2/intel-signed/sof-tgl.ri /boot/firmware/
sudo cp v2.2.x/sof-tplg-v2.2.1/sof-hda-generic-2ch.tplg /boot/firmware/
cd ..
make
```

If the destination files already exist, compare them before replacing them. The driver first requests the base name through firmware(9); if unavailable, it reads `/boot/firmware/<name>.ri` or `.tplg`, then `/boot/firmware/intel/sof/<name>.ri` or `/boot/firmware/intel/sof-tplg/<name>.tplg`. Raw files must be regular files between 1 byte and 16 MiB. Tunable overrides are simple base names without paths or extensions.

To override automatic topology selection or the default firmware filename, specify the base name without directory paths or extensions before loading the driver:

* At runtime (via kenv before kldload):

```sh
sudo kenv hw.snd_intel_sof.tplg="sof-hda-generic-4ch"
# Optional, only if overriding the chip's default firmware name:
sudo kenv hw.snd_intel_sof.fw="sof-tgl"
```

* At boot (in /boot/loader.conf):
```conf
hw.snd_intel_sof.tplg="sof-hda-generic-4ch"
hw.snd_intel_sof.fw="sof-tgl"
```


## Temporary Driver Handoff

The SOF module's probe is disabled by default. First, find your Intel audio controller's driver unit (`hdac0`) and PCI location (`pci0:0:31:3`) with `pciconf(8)`:

```sh
pciconf -lv | grep -B 3 -i multimedia
```

Example output:

```text
hdac0@pci0:0:31:3:	class=0x040100 rev=0x20 hdr=0x00 vendor=0x8086 device=0xa0c8 ...
    vendor     = 'Intel Corporation'
    device     = 'Tiger Lake-LP Smart Sound Technology Audio Controller'
    class      = multimedia
```

Stop any running audio applications, enable `snd_intel_sof`, detach the competing `hdac` device (using either its unit name `hdac0` or the `pci<D>:<B>:<S>:<F>` address from `pciconf -lv`), and load `snd_intel_sof.ko`:

```sh
sudo kenv hw.snd_intel_sof.enable=1
sudo devctl detach hdac0
sudo kldload ./snd_intel_sof.ko
cat /dev/sndstat
```

*(You can also pass the PCI location directly, for example `sudo devctl detach pci0:0:31:3`.)* If `snd_intel_sof.ko` was already loaded before detaching `hdac0`, unload and reload it (`sudo kldunload snd_intel_sof && sudo kldload ./snd_intel_sof.ko`) to trigger a fresh probe. To restore the built-in `snd_hda(4)` driver without rebooting, unload `snd_intel_sof` and rescan the PCI bus (`sudo kldunload snd_intel_sof && sudo devctl rescan pci0`).

## Persistent Post-Mount Boot Setup

Do not use `hint.hdac.0.disabled="1"`. That hint marks the PCI `device_t` slot as disabled, so `newbus` skips normal probing and the SOF controller must later be enabled manually with `devctl enable`. It prevents a clean automatic handoff after root and `/boot/firmware/` become available.

Install the module after a successful build:

```sh
make
sudo install -m 0555 ./snd_intel_sof.ko /boot/modules/
sudo kldxref /boot/modules
```

Enable it in `/boot/loader.conf` and reboot:
```conf
# /boot/loader.conf
hw.snd_intel_sof.enable="1"
```

or run in command line:
```sh
kenv hw.snd_intel_sof.enable=1
```

Create `/etc/rc.local` with mode `0755` to detach the standard HDA controller after root and firmware become available (`sleep` required due to delay of snd_hda during detach, it depends on hardware state):

```sh
#!/bin/sh
if devinfo -u | grep -q "hdac0"; then
    devctl detach -f hdac0
fi
sleep 1
kldload snd_intel_sof
```

```sh
sudo chmod 0755 /etc/rc.local
```

Verify the actual competing device and PCM unit with `devinfo -rv` and `cat /dev/sndstat`; replace `hdac0` if your host uses a different unit.

## Using Audio

```sh
cat /dev/sndstat
mixer -f /dev/mixer0
mixer -f /dev/mixer0 vol=0.75
ossplay -d /dev/dsp0 example.wav
ossrecord -d/dev/dsp0 -c2 -s48000 -t3 capture.wav
```

The tested `mixer` uses normalized values between `0.0` and `1.0`. `mic` and `rec` control the DMIC and headset DSP capture PGAs in hardware; `0.00` mutes capture. A detected 3.5 mm TRRS headset microphone uses the HDA1.IN capture pipeline and SD1; otherwise capture uses the internal DMIC on SD0. `pcm` remains software playback volume, and `vol` controls the detected DAC/output mute. Use the actual PCM unit reported by `/dev/sndstat`.

The experimental `hw.snd_intel_sof.headset_mic` control selects the capture source: `-1` uses automatic detection, `0` forces the internal DMIC, and `1` forces the headset microphone while the headphone jack is plugged in. For example, `sudo sysctl hw.snd_intel_sof.headset_mic=0` selects the internal microphone; set it back to `-1` for automatic selection. Switching is supported during capture. If the HDA capture pipeline is unavailable or the hardware PCM format is not 48 kHz stereo S32_LE, capture remains on the DMIC. Automatic 4-pole versus 3-pole discrimination has not been validated; ALC287 headset capture and automatic detection are unverified. `mic` and `rec` also mirror gain and mute to the configured headset ADC.

Headphone playback has been heard on the tested ALC255 system; a physical plug/unplug switching test remains outstanding in the local test session. Device-only suspend/resume has been tested, but whole-system sleep/wake and audible continuity across suspend are not established. See the [Testing Guide](TESTING.md) and [manual draft](../snd_intel_sof.4.md)
