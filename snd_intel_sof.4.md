# NAME

`snd_intel_sof` - Intel Sound Open Firmware (SOF) IPC3 audio and digital microphone (DMIC) driver for FreeBSD

# SYNOPSIS

To enable probing and disable the competing controller on the tested host, place the following lines in loader.conf(5):

```sh
hint.hdac.0.disabled="1"
hw.snd_intel_sof.enable="1"
```

Place matching IPC3 `sof-tgl.ri` and `sof-hda-generic-2ch.tplg` in `/boot/firmware/`, then load the driver after root is mounted. Identify the target controller with pciconf(8) and detach its competing driver only after confirming the device:

```sh
devctl detach hdac0
kenv hw.snd_intel_sof.enable=1
kldload snd_intel_sof
```

Loading `snd_intel_sof` early from loader.conf(5) does not by itself guarantee raw files are available when the device attaches. For early loading, a preloaded firmware(9) bundle is an alternative; raw-file post-mount attachment is described in the User Guide.

The controller must not be attached to a competing driver. See the [User Guide](docs/USER_GUIDE.md) for handoff and boot configuration.

# DESCRIPTION

The snd_intel_sof driver provides full-duplex audio playback and internal digital microphone (DMIC) capture for Intel Converged Audio, Voice, and Speech (cAVS) controllers supported by Sound Open Firmware (SOF).

On modern Intel laptops (such as Tiger Lake and newer platforms), built-in microphones use a Pulse-Density Modulation (PDM) interface connected directly to the cAVS Audio DSP rather than to an external High Definition Audio (HDA) codec. Because the standard FreeBSD snd_hda(4) driver only communicates with HDA codecs, internal microphones on these systems are unavailable without an SOF driver.

The snd_intel_sof driver initializes the Intel cAVS Audio DSP, loads SOF firmware (sof-tgl) and an IPC3 audio topology (sof-hda-generic-2ch), enables the DSP's PDM DMIC capture pipeline, configures the external HDA codec routes for internal speakers and 3.5 mm analog headphones, and registers a sound(4) PCM and mixer device (/dev/dsp0 and /dev/mixer0). Version 0.1.1 supports automatic speaker/headphone switching through unsolicited jack-sense events and hardware master volume with active-output mute. USB audio is handled separately by snd_uaudio(4).

The hardware PCM channels operate at a fixed 48 kHz sample rate in stereo S32_LE format. FreeBSD sound(4) virtual channels (vchans) automatically convert sample rates and formats for userland applications.

# HARDWARE

The tested development target is the Intel Tiger Lake-LP cAVS 2.5 audio controller, PCI vendor `0x8086`, device `0xa0c8`, on one system with a Realtek ALC255 codec. The source also contains Alder Lake-P `0x51c8` and Raptor Lake-P `0x51ca` IDs, but those devices and their firmware are not validated by this project.

# SYSCTL VARIABLES

`hw.snd_intel_sof.version` is a read-only string reporting the driver version, currently `0.1.1`. It is separate from the kernel linker module revision.

`hw.snd_intel_sof.debug` controls driver diagnostics: `0` disables debug logs, `1` enables lifecycle and trace-window messages, and `2` adds periodic polling and codec readbacks. It is also a loader tunable. `debug.bootverbose` enables driver attach/probe information where exposed by the running kernel; it does not by itself enable level-1/2 logs. `hw.snd.verbose` controls FreeBSD sound(4) diagnostic detail. Verbose settings can produce substantial log output.

# LOADER TUNABLES

- `hw.snd_intel_sof.enable`: Set to `1` before loading the driver to allow PCI probing. Default: `0`.
- `hw.snd_intel_sof.fw`: Optional firmware registration or raw-file base name; default `sof-tgl` on Tiger Lake-LP.
- `hw.snd_intel_sof.tplg`: Optional topology registration or raw-file base name; default `sof-hda-generic-2ch`.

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

The examples assume unit 0 and installed OSS utilities. On the tested FreeBSD mixer, volume values use the normalized 0.0-1.0 scale.

# DIAGNOSTICS

Inspect `dmesg` for firmware loading, `FW_READY`, topology creation, codec configuration, and errors such as `playback PPLC RUN after TRIG_START failed` or `resume failed`. A successful IPC reply or a device node alone does not establish audible playback. The [Developer Guide](docs/DEVELOPMENT.md) describes verbose diagnostics and trace decoding.

# SEE ALSO

sound(4), snd_hda(4), snd_uaudio(4), devctl(8), kldload(8), loader.conf(5), mixer(8), mdoc(7), style(9)

# HISTORY

Version `0.1.1` adds analog headphone output and automatic jack-sense switching to the out-of-tree experimental FreeBSD driver. This Markdown draft is intended for review before conversion to mdoc(7); no FreeBSD release inclusion is claimed.

# AUTHORS

Project contributors. Copyright holder and authorship information must be confirmed before publication.

# CAVEATS

Codec selection and route support are limited. Headphone playback has been heard on the tested Tiger Lake-LP/ALC255 system, but physical plug/unplug switching was not verified in the local test session. Automatic events require a headphone pin with presence detection and unsolicited-response support. Device-only suspend/resume has been exercised, but whole-system sleep/wake and audio continuity have not been verified. Nonzero capture RMS can be noise, not proof of microphone quality. Firmware and topology must match the IPC3 ABI and target hardware.