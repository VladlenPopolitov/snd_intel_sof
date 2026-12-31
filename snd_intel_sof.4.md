# NAME

`snd_intel_sof` - Intel Sound Open Firmware (SOF) IPC3 audio and digital microphone (DMIC) driver for FreeBSD

# SYNOPSIS

Install the module and rc.d service, then enable and start it:

```sh
make
sudo make install
sudo sysrc snd_intel_sof_enable="YES"
sudo service snd_intel_sof start
service snd_intel_sof status
sudo service snd_intel_sof stop
```

The service runs after filesystems are available and before mixer initialization. Remove obsolete SOF-specific loader, kld_list and rc.local handoff entries when migrating; preserve unrelated settings. Do not use `hint.hdac.0.disabled="1"`.

Place matching IPC3 `sof-tgl.ri` and `sof-hda-generic-2ch.tplg` in `/boot/firmware/`, then load the driver after root is mounted. Identify the target controller with pciconf(8) and detach its competing driver only after confirming the device:

```sh
devctl detach hdac0
kenv hw.snd_intel_sof.enable=1
kldload snd_intel_sof
devctl attach pci0:0:31:3
```

Loading `snd_intel_sof` early from loader.conf(5) does not by itself guarantee raw files are available when the device attaches. For early loading, a preloaded firmware(9) bundle is an alternative; raw-file post-mount attachment is described in the User Guide.

The controller must not be attached to a competing driver. See the [User Guide](docs/USER_GUIDE.md) for handoff and boot configuration.

# DESCRIPTION

The snd_intel_sof driver provides full-duplex audio playback and internal digital microphone (DMIC) capture for Intel Converged Audio, Voice, and Speech (cAVS) controllers supported by Sound Open Firmware (SOF).

On modern Intel laptops (such as Tiger Lake and newer platforms), built-in microphones use a Pulse-Density Modulation (PDM) interface connected directly to the cAVS Audio DSP rather than to an external High Definition Audio (HDA) codec. Because the standard FreeBSD snd_hda(4) driver only communicates with HDA codecs, internal microphones on these systems are unavailable without an SOF driver.

The snd_intel_sof driver initializes the Intel cAVS Audio DSP, loads SOF firmware and an IPC3 topology, enables PDM DMIC and supported TRRS headset microphone capture, configures speaker/headphone routes, and registers sound(4) PCM and mixer devices. Version 0.1.5 adds an rc.d service for boot and runtime handoff. USB audio remains handled by snd_uaudio(4).

Unless a topology is manually specified, the driver selects among 1-, 2-, and 4-channel DMIC capture formats advertised by ACPI NHLT, in descending order. If a selected topology file is missing, it tries the next advertised format and prints a retry notice to `dmesg` regardless of debug level. Other load errors stop selection. When NHLT is unavailable or has no supported format, it tries the default 2-channel topology. The 1- and 4-channel paths remain unverified on hardware. See [DMIC topology selection](docs/DMIC_TOPOLOGY.md) for details.

# HARDWARE

The tested target is Intel Tiger Lake-LP cAVS 2.5, PCI vendor `0x8086`, device `0xa0c8`, with a Realtek ALC255/ALC287-family codec path. The source also registers Comet Lake-LP/H `0x02c8`/`0x06c8`, Ice Lake-LP `0x34c8`, Jasper Lake `0x4dc8`, Tiger Lake-H `0x43c8`, Alder Lake-P/M/N `0x51c8`/`0x51cc`/`0x54c8`, and Raptor Lake-P/S `0x51ca`/`0x7a50`. Those community IDs require separate hardware, firmware, and topology validation. Meteor Lake and later IPC4-only platforms are not included.

# SYSCTL VARIABLES

`hw.snd_intel_sof.version` is a read-only string reporting the driver version, currently `0.1.5`. It is separate from the kernel linker module revision.

`hw.snd_intel_sof.headset_mic` selects the capture source: `-1` uses automatic detection, `0` selects the internal DMIC, and `1` selects the headset microphone while the headphone jack is plugged in. If the headset pipeline or matching 48 kHz stereo S32_LE PCM format is unavailable, the driver uses the DMIC.

`hw.snd_intel_sof.debug` controls driver diagnostics: `0` disables debug logs, `1` enables lifecycle and trace-window messages, and `2` adds periodic polling and codec readbacks. It is also a loader tunable. `debug.bootverbose` enables driver attach/probe information where exposed by the running kernel; it does not by itself enable level-1/2 logs. `hw.snd.verbose` controls FreeBSD sound(4) diagnostic detail. Verbose settings can produce substantial log output.

# LOADER TUNABLES

The rc.d service uses `snd_intel_sof_enable` (default `NO`) and optional rc.conf variables `snd_intel_sof_fw`, `snd_intel_sof_tplg`, `snd_intel_sof_headset_mic`, and `snd_intel_sof_debug` to set the corresponding kernel environment values before loading. `snd_intel_sof_module` optionally overrides the default `/boot/modules/snd_intel_sof.ko` path. Firmware and topology changes require a service restart.

- `hw.snd_intel_sof.enable`: Set to `1` before loading the driver to allow PCI probing. Default: `0`.
- `hw.snd_intel_sof.fw`: Optional firmware registration or raw-file base name; default `sof-tgl` on Tiger Lake-LP.
- `hw.snd_intel_sof.tplg`: Optional topology registration or raw-file base name; overrides NHLT selection without fallback. If NHLT provides no supported format, the automatic default is `sof-hda-generic-2ch`.

The driver does not implement `hint.pcm.0.fw` or `hint.pcm.0.tplg`. Overrides are base names, not arbitrary paths; `.ri` and `.tplg` are appended for raw files.

# FILES

- `/boot/firmware/sof-tgl.ri`, `/boot/firmware/sof-hda-generic-2ch.tplg`: Raw IPC3 inputs. Nested alternatives are `/boot/firmware/intel/sof/` and `/boot/firmware/intel/sof-tplg/`.
- `sof_fw_bundle.ko`: Optional firmware(9) module registering `sof-tgl` and `sof-hda-generic-2ch`; registered images take precedence over raw files.
- `snd_intel_sof.ko`: Driver kernel module.
- `/dev/dsp0`, `/dev/mixer0`: Example PCM and mixer device nodes; the assigned unit can differ.
- `/dev/sndstat`: Sound device status.
- `sof-tgl.ldc`: Optional matching SOF log dictionary for offline trace decoding; not part of the firmware bundle.

# EXAMPLES

```sh
cat /dev/sndstat
mixer -f /dev/mixer0 vol=0.75
ossplay -d /dev/dsp0 example.wav
ossrecord -d/dev/dsp0 -c2 -s48000 -t3 capture.wav
```

```sh
mixer -f /dev/mixer1 mic=0.75
mixer -f /dev/mixer1 rec=0.75
mixer -f /dev/mixer1 mic=0.00
mixer -f /dev/mixer1 rec=0.00
```

The examples assume unit 0 and installed OSS utilities. On the tested FreeBSD mixer, volume values use the normalized 0.0-1.0 scale.

# DIAGNOSTICS

Inspect `dmesg` for firmware loading, `FW_READY`, topology creation, codec configuration, and errors such as `playback PPLC RUN after TRIG_START failed` or `resume failed`. A successful IPC reply or a device node alone does not establish audible playback. The [Developer Guide](docs/DEVELOPMENT.md) describes verbose diagnostics and trace decoding.

# SEE ALSO

sound(4), snd_hda(4), snd_uaudio(4), devctl(8), kldload(8), loader.conf(5), mixer(8), mdoc(7), style(9)

# HISTORY

Version `0.1.5` adds an rc.d service and staged install support. Version `0.1.4` added TRRS headset microphone capture and dynamic source switching. Version `0.1.3` added NHLT-based DMIC topology selection and ordered fallback across advertised formats. Version `0.1.2` added hardware DMIC PGA gain/mute, iDisplay RIRB resume resilience, 11 cAVS 2.x IPC3 PCI IDs, and persistent post-mount boot handoff to the out-of-tree experimental FreeBSD driver.

# AUTHORS

The driver and this manual page were written by Vladlen Popolitov vladlen@FreeBSD.org in 2026.

# CAVEATS

Codec selection and route support are limited. `mic` and `rec` control the capture gain, and the last setting determines gain. TRRS headset capture has been tested on ALC255; ALC287 headset capture and automatic 3-pole versus 4-pole discrimination remain unverified. Device-only suspend/resume has been exercised, but whole-system sleep/wake and audible continuity across suspend are not established. Firmware and topology must match the IPC3 ABI and target hardware.
