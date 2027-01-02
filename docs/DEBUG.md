# SOF Driver Debug Setup

> **Historical Note (2026-12-27, v0.1.0):** This file preserves the initial bring-up notes using `hint.hdac.0.disabled="1"` and `sof_fw_bundle.ko`. For current `v0.2.0` installation and service management (`rc.d/snd_intel_sof` and `/boot/firmware/{ipc3,ipc4}/`), see the [User Guide](USER_GUIDE.md) and [Developer Guide](DEVELOPMENT.md).


## Host and Device

The debug host is FreeBSD 14.4-RELEASE-p7 amd64. The Intel Tiger Lake audio controller is PCI `8086:a0c8` at `pci0:0:31:3`.

## Persistent Boot Settings

The built-in `snd_hda` driver cannot be unloaded with `kldunload`. Disable its HDA controller instance before device probing by keeping this line in `/boot/loader.conf`:

```conf
hint.hdac.0.disabled="1"
```

The current `/etc/rc.conf` `kld_list` preserves the existing `i915kms` and `cuse` entries, then loads the firmware bundle before the local SOF module:

```conf
kld_list="i915kms cuse /home/vlad/Development/my/snf_sof/firmware/sof_fw_bundle.ko /home/vlad/Development/my/snf_sof/snd_intel_sof.ko"
```

These absolute paths point at this checkout. Update them if the repository moves. The loader hint and module list take effect at boot; reboot to verify automatic SOF attachment.

## Live Handoff

If `snd_hda` already attached before these settings were applied, detach the controller and reload the SOF module so its PCI probe runs again:

```sh
sudo devctl detach pci0:0:31:3
sudo kldunload snd_intel_sof
sudo kldload /home/vlad/Development/my/snf_sof/snd_intel_sof.ko
```

The firmware bundle must be loaded before the SOF driver. The current session required this live handoff; `devctl detach` alone did not cause the already-loaded SOF module to probe again.

## Checks

Confirm the controller is attached to SOF rather than `hdac`:

```sh
devinfo -rv | grep -E 'pcm0 <Intel Tiger Lake|hdac0'
kldstat | grep -E 'sof_fw_bundle|snd_intel_sof'
```

Then run the playback check:

```sh
ossplay -d /dev/dsp0 drama.wav
```

Observed results on 2026-12-27:

- Before the live handoff, `/dev/dsp0` was backed by the Realtek HDA endpoint; `ossplay` exited without error output. That does not independently confirm audible playback.
- After the handoff, `pcm0` attached as the Intel Tiger Lake-LP SOF Audio Controller and `hdac0` was absent.
- Playback through SOF reported `audio write: Operation timed out`; SOF playback is not confirmed working.

## Capture Experiment

For the earlier 48 kHz S32_LE stereo capture test, this runtime setting was applied after loading the driver:

```sh
sudo sysctl dev.pcm.0.rec.vchanformat=s32le:2.0
```

It resets when the PCM device is reloaded and did not resolve the capture failure. Capture remains unverified; do not treat successful device attachment as proof of working audio I/O.

## Required software 

### ossplay

```sh
sudo pkg install oss
```

### sof_logger

cmake in `sof` repository.



## Firmware and Build

1. Download a compatible IPC3 archive from [thesofproject/sof-bin releases](https://github.com/thesofproject/sof-bin/releases) and review its license and redistribution terms. Extract the archive in a working directory. Select matching firmware, topology, and optional logging dictionary from the same release; the `sof-ipc4` directories are not the IPC3 inputs used here.
2. Set `SOF_BIN_DIR` to the extracted release directory. For example, an archive may unpack to `sof-bin-2026.09.2`; use the directory and release you actually downloaded.
3. From the repository root, copy the required files and build both modules:

```sh
SOF_BIN_DIR=/path/to/extracted/sof-bin-release
cp "$SOF_BIN_DIR/sof/sof-tgl.ri" firmware/sof-tgl.ri
cp "$SOF_BIN_DIR/sof-tplg/sof-hda-generic-2ch.tplg" firmware/sof-hda-generic-2ch.tplg
make -C firmware
make
```

For trace analysis only, retain the matching `sof/sof-tgl.ldc` separately; it is not embedded in `sof_fw_bundle.ko`. The firmware module registers the names `sof-tgl` and `sof-hda-generic-2ch`. The supplied bundle does not register Alder Lake or Raptor Lake firmware.
