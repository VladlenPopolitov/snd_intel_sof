User Guide

This driver provides full-duplex audio playback and internal digital microphone (DMIC) capture on FreeBSD (amd64) for supported Intel Converged Audio, Voice, and Speech (cAVS 2.5) controllers using Sound Open Firmware (SOF) IPC3.
Tested Hardware Status: Verified on an Intel Tiger Lake-LP laptop (PCI 8086:a0c8) with a Realtek ALC255 HDA codec (internal speakers + internal PDM DMIC). Alder Lake-P and Raptor Lake-P PCI IDs are registered in the driver table as experimental.

1. Prerequisites & Hardware Identification

Install Python 3 (for the automated test suite) and oss utilities (ossplay / ossrecord), and ensure /usr/src/sys matches your running FreeBSD kernel:
sh
sudo pkg install -y python3 oss
Use code with caution.
Identify your Intel audio controller's PCI ID, PCI location, and current driver unit (hdac0):
sh
pciconf -lv | grep -B 3 -i multimedia
Use code with caution.
Example output on a Tiger Lake-LP laptop:
text
hdac0@pci0:0:31:3:	class=0x040100 rev=0x20 hdr=0x00 vendor=0x8086 device=0xa0c8 subvendor=0x1043 subdevice=0x1e21
    vendor     = 'Intel Corporation'
    device     = 'Tiger Lake-LP Smart Sound Technology Audio Controller'
    class      = multimedia
Use code with caution.
Note the device= ID (0xa0c8), the hdac unit (hdac0), and the PCI address (pci0:0:31:3) for the steps below.

2. Intel CPU & Firmware Compatibility Table

Because Intel's binary firmware is distributed separately from this driver, download the official thesofproject/sof-bin release archive (v2026.09.2 is the verified baseline) and pick the files matching your CPU model.
This driver currently speaks SOF IPC3 (sof/*.ri + sof-tplg/*.tplg). Newer Intel platforms (Meteor Lake and later) ship only IPC4 firmware (sof-ipc4/), which is planned for a future release:

Intel CPU Generation	Common PCI ID(s)	Firmware Binary (sof-bin path)	Topology (sof-bin path)	IPC	sof-bin FW Version	Driver Status
10th Gen Comet Lake
	8086:02c8, 8086:06c8	sof/sof-cml.ri	sof-tplg/sof-hda-generic-2ch.tplg	IPC3	v2.2.x	Not in PCI table yet (IPC3 compatible)
10th Gen Ice Lake
	8086:34c8	sof/sof-icl.ri	sof-tplg/sof-hda-generic-2ch.tplg	IPC3	v2.2.x	Not in PCI table yet (IPC3 compatible)
11th Gen Jasper Lake
	8086:4dc8	sof/sof-jsl.ri	sof-tplg/sof-hda-generic-2ch.tplg	IPC3	v2.2.x	Not in PCI table yet (IPC3 compatible)
11th Gen Tiger Lake-LP / H
	8086:a0c8 (LP), 8086:43c8 (H)	sof/sof-tgl.ri	sof-tplg/sof-hda-generic-2ch.tplg	IPC3	v2.2.x	Tested & Verified (8086:a0c8)
12th Gen Alder Lake-P / M / N
	8086:51c8, 8086:51cc, 8086:54c8	sof/sof-adl.ri	sof-tplg/sof-hda-generic-2ch.tplg	IPC3 (also has IPC4)	v2.2.x (IPC3) / v2.12+ (IPC4)	Experimental (8086:51c8 in PCI table)
13th/14th Gen Raptor Lake-P / S
	8086:51ca, 8086:7a50	sof/sof-rpl.ri	sof-tplg/sof-hda-generic-2ch.tplg	IPC3 (also has IPC4)	v2.2.x (IPC3) / v2.12+ (IPC4)	Experimental (8086:51ca in PCI table)
Core Ultra Series 1 (Meteor Lake)
	8086:7e28	sof-ipc4/mtl/sof-mtl.ri	sof-ipc4-tplg/sof-hda-generic-2ch.tplg	IPC4 only	v2.15	Unsupported (requires IPC4)
Core Ultra Series 2 (Arrow Lake)
	8086:7728, 8086:ae28	sof-ipc4/arl/sof-arl.ri	sof-ipc4-tplg/sof-hda-generic-2ch.tplg	IPC4 only	v2.15	Unsupported (requires IPC4)
Core Ultra Series 2 (Lunar Lake)
	8086:a828	sof-ipc4/lnl/sof-lnl.ri	sof-ipc4-tplg/sof-hda-generic-2ch.tplg	IPC4 only	v2.15	Unsupported (requires IPC4)
Core Ultra Series 3 (Panther Lake)
	8086:e428	sof-ipc4/ptl/sof-ptl.ri	sof-ipc4-tplg/sof-hda-generic-2ch.tplg	IPC4 only	v2.15	Unsupported (requires IPC4)


3. Download Firmware & Build the Driver

1. Download and extract sof-bin-2026.09.2.tar.gz:
sh
fetch https://github.com
tar -xzf sof-bin-2026.09.2.tar.gz
Use code with caution.
2. Copy the firmware and topology into firmware/ (example for Tiger Lake-LP):
sh
cp sof-bin-2026.09.2/sof/sof-tgl.ri firmware/
cp sof-bin-2026.09.2/sof-tplg/sof-hda-generic-2ch.tplg firmware/
Use code with caution.
(Optional: keep sof-bin-2026.09.2/sof/sof-tgl.ldc separately if you plan to decode DSP trace logs; see docs/DEVELOPMENT.md.)
3. Build the driver and firmware bundle from the repository root:
sh
make
Use code with caution.
Running make in the repository root builds both snd_intel_sof.ko and firmware/sof_fw_bundle.ko automatically.

4. Temporary Runtime Handoff (No Reboot Required)

snd_intel_sof.ko disables probing by default (hw.snd_intel_sof.enable=0) so it never collides with FreeBSD's built-in snd_hda(4) driver unexpectedly. To test at runtime:
1. Stop any running audio applications (pulseaudio, pipewire, browsers).
2. Load the firmware bundle, enable snd_intel_sof, detach hdac0 (or your pci0:0:31:3 device from pciconf -lv), and load snd_intel_sof.ko:
sh
sudo kldload ./firmware/sof_fw_bundle.ko
sudo kenv hw.snd_intel_sof.enable=1
sudo devctl detach hdac0
sudo kldload ./snd_intel_sof.ko
cat /dev/sndstat
Use code with caution.
Expected /dev/sndstat output:
text
pcm0: <Intel Tiger Lake-LP SOF Audio Controller> (play/rec) default
Use code with caution.
(To restore the built-in snd_hda(4) driver without rebooting: sudo kldunload snd_intel_sof && sudo devctl rescan pci0.)

5. Persistent Boot Configuration

Once runtime testing succeeds, install both kernel modules into /boot/modules and update kldxref:
sh
sudo install -m 0555 firmware/sof_fw_bundle.ko /boot/modules/
sudo install -m 0555 snd_intel_sof.ko /boot/modules/
sudo kldxref /boot/modules
Use code with caution.
Add the following settings to /boot/loader.conf (using the hdac unit number you confirmed in pciconf -lv, usually 0):
conf
# /boot/loader.conf
hint.hdac.0.disabled="1"
hw.snd_intel_sof.enable="1"
sof_fw_bundle_load="YES"
snd_intel_sof_load="YES"
Use code with caution.
Note: Because snd_hda(4) is compiled into the FreeBSD GENERIC kernel, hint.hdac.0.disabled="1" is required so hdac0 does not claim the Intel audio controller before snd_intel_sof attaches. If you have a second hdac device (such as a discrete GPU HDMI audio controller on hdac1), leaving hint.hdac.1 untouched preserves it.

6. Using Audio & Mixer Controls

Check /dev/sndstat and inspect mixer controls:
sh
cat /dev/sndstat
mixer -f /dev/mixer0
Use code with caution.
Adjust volume and test playback and DMIC microphone recording:
sh
# Master volume uses normalized values (0.00 = hardware mute, 0.75 = 75%, 1.00 = 100%)
mixer -f /dev/mixer0 vol=0.75

# Play a WAV file through internal speakers
ossplay -d /dev/dsp0 example.wav

# Record 3 seconds from the internal digital microphone (48 kHz, stereo, S32_LE)
ossrecord -d /dev/dsp0 -c 2 -s 48000 -t 3 capture.wav
Use code with caution.
• vol: Controls the HDA codec DAC output gain and hardware speaker pin mute (vol=0.00 mutes the speaker pin).
• pcm: Controlled via FreeBSD sound(4) software volume (SD_F_SOFTPCMVOL).
• mic / rec: Registered for OSS compatibility; hardware DMIC PGA gain control is planned for a future release.
• Format: Hardware DMA runs at 48000 Hz, stereo, S32_LE; FreeBSD sound(4) virtual channels (vchans) automatically convert other sample rates and formats for applications.
For current limitations (3.5mm headphone jack switching, HDMI/DP audio, whole-system sleep/wake), see snd_intel_sof.4.md and docs/TESTING.md.
