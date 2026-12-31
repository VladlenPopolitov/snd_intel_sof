# DMIC Topology Selection and Fallback

## Automatic Selection

When the driver attaches, it reads the system firmware's ACPI NHLT table and examines the formats advertised by DMIC capture endpoints. It selects the largest supported channel count among 1, 2, and 4; other counts are ignored. Unless `hw.snd_intel_sof.tplg` is set, that count selects the topology:

| NHLT result | Topology base name |
|---|---|
| 1 channel | `sof-hda-generic-1ch` |
| 2 channels | `sof-hda-generic-2ch` |
| 4 channels | `sof-hda-generic-4ch` |
| NHLT missing, malformed, or no supported DMIC format | `sof-hda-generic-2ch` |

The 1-, 2-, and 4-channel choices are this driver's selection policy for common Intel cAVS PDM configurations and SOF generic topology variants, not a universal hardware limit. The bundled SOF ABI allows up to four PDM controllers and eight microphone channels; some SOF releases also include 3-channel topologies. This driver ignores those other advertised channel counts. Availability of each generic topology varies by SOF release. The advertised channel count does not necessarily equal the number of physical microphones and does not guarantee working capture. The 1- and 4-channel paths have not been verified on hardware.

A `.tplg` topology defines the DSP audio pipeline. It is separate from the CPU-specific `.ri` DSP firmware. Detecting a 4-channel format selects a 4-channel topology, not a different firmware file.

## Missing-File Fallback

The driver looks for each selected topology through firmware(9), then as a raw file in `/boot/firmware/` and `/boot/firmware/intel/sof-tplg/`. Automatic selection tries only supported formats actually advertised in NHLT, in descending order: 4, then 2, then 1 channel. For example, an NHLT mask of `{4, 2}` tries 4ch then 2ch, `{2, 1}` tries 2ch then 1ch, and `{2}` tries only 2ch. If NHLT is missing, malformed, or advertises no supported DMIC format, the driver tries only the default 2-channel topology.

If a candidate is missing (`ENOENT`) and another advertised candidate remains, the driver unconditionally logs a notice to `dmesg` and tries the next candidate. Other errors stop the chain immediately. If the final candidate fails, driver initialization fails; a successful fallback does not guarantee capture works.

A manually selected topology is never replaced by this fallback. If the requested file is missing or fails to load, initialization fails.

## See the Detected Channels

Fallback notices are logged even with debug disabled. To also see the detected channels, mask, and successfully loaded topology, set debug level 1 before loading or reloading the module, following the [driver handoff instructions](USER_GUIDE.md#temporary-driver-handoff), then check the kernel log:

```sh
sudo kenv hw.snd_intel_sof.debug=1
# Load or reload snd_intel_sof, then:
dmesg | grep -E 'ACPI NHLT|target fw=|not found; trying|loaded firmware|loaded topology|topology .*load failed'
```

For example, a system advertising both 4- and 2-channel formats with only the 2-channel topology installed can log:

```text
pcm0: ACPI NHLT: detected 4-channel DMIC capture endpoint (format mask=0x06)
pcm0: topology 'sof-hda-generic-4ch' not found; trying 'sof-hda-generic-2ch'
pcm0: loaded topology 'sof-hda-generic-2ch' (44247 bytes)
```

The mask uses `0x01` for 1 channel, `0x02` for 2 channels, and `0x04` for 4 channels. The PCM unit and file size are examples. If the selected 4-channel topology loads, the final line instead names `sof-hda-generic-4ch`. The detected channel count is still logged when a manual topology override is set, but the override controls which topology is loaded.

## Manual Overrides

Use the following example only when the 4-channel IPC3 topology and Tiger Lake firmware match your hardware. Install the matching files first, for example `/boot/firmware/sof-hda-generic-4ch.tplg` and `/boot/firmware/sof-tgl.ri`; consult the [firmware installation guide](USER_GUIDE.md#example-of-the-firmware-install). Use base names without paths or extensions. The `fw` override is optional when `sof-tgl` is already the chip default.

For the current boot, set the values before loading the module:

```sh
sudo kenv hw.snd_intel_sof.tplg="sof-hda-generic-4ch"
sudo kenv hw.snd_intel_sof.fw="sof-tgl"
sudo kenv hw.snd_intel_sof.debug=1
```

If the module is already loaded, stop audio applications and reload it for the new values to take effect:

```sh
sudo kldunload snd_intel_sof
sudo kldload ./snd_intel_sof.ko
cat /dev/sndstat
```

Use the correct module path for your installation. Check the log as shown above to verify the target and loaded topology; the loaded firmware is also logged. If the module is not already loaded, follow the [driver handoff instructions](USER_GUIDE.md#temporary-driver-handoff) instead.

For subsequent boots, place these entries in `/boot/loader.conf`:

```conf
hw.snd_intel_sof.tplg="sof-hda-generic-4ch"
hw.snd_intel_sof.fw="sof-tgl"
```

To return to automatic topology selection and the chip's default firmware for the current boot, remove both environment overrides before reloading the module:

```sh
sudo kenv -u hw.snd_intel_sof.tplg
sudo kenv -u hw.snd_intel_sof.fw
```

Also remove any corresponding entries from `/boot/loader.conf` if they were configured there, or they will be restored at the next boot. Remove only the `tplg` override if you want automatic topology selection while retaining a custom firmware choice.