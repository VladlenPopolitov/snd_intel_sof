# Windows SST/OED Driver Reference Report

## Scope and Safety

This is an analysis-only report. No FreeBSD source was changed for this investigation, no Windows `.sys` was loaded on FreeBSD, and no Windows firmware file was used.

## Package Evidence

Package: `/mnt/share/Windows/work/drivers/iSST_7767`

## INF Hardware IDs

### Intel SST OED

`IntcOED.inf` matches DSP controller devices in the `INTELAUDIO` namespace:

- `INTELAUDIO\DSP_CTLR_DEV_A0C8&VEN_8086&DEV_0222`
- `INTELAUDIO\DSP_CTLR_DEV_43C8&VEN_8086&DEV_0222`
- `INTELAUDIO\DSP_CTLR_DEV_F0C8&VEN_8086&DEV_0222`
- `INTELAUDIO\DSP_CTLR_DEV_7AD0&VEN_8086&DEV_0222`
- `INTELAUDIO\DSP_CTLR_DEV_7A50&VEN_8086&DEV_0222`
- `INTELAUDIO\DSP_CTLR_DEV_51C8&VEN_8086&DEV_0222` through `51CF`
- `INTELAUDIO\DSP_CTLR_DEV_54C8&VEN_8086&DEV_0222`

The package also lists an OED service and topology copy section. The INF device string for Tiger Lake is represented as `DSP_CTLR_DEV_A0C8`.

### Intel Audio Bus

`IntcAudioBus.inf` matches the PCI function directly:

- `PCI\VEN_8086&DEV_A0C8&CC_0401`
- `PCI\VEN_8086&DEV_A0C8&CC_040380`

It also has equivalent matches for Alder Lake, Raptor Lake, and other controllers. The exact Tiger Lake PCI ID is `8086:A0C8`.

## INF Firmware and Topology Files

OED INF copy/source files:

- Driver: `IntcOED.sys`
- Topology binary: `IntcOEDTopology.oec`
- Topology XML: `IntcOEDTopology.xml`
- TGL firmware: `dsp_fw_tgl_release.bin`
- TGL Intel WOV library: `dsp_lib_intel_wov_tgl_release.bin`
- TGL WHM library: `dsp_lib_whm_tgl_release.bin`

The INF registry parameter points to:

- `TopologyPath=Topology\IntcOEDTopology.oec`

This package therefore uses a compiled `.oec` topology at runtime, with `.xml` as a source/reference representation.

## Playback Chain in IntcOEDTopology.xml

The XML is an OED stage graph rather than a SOF IPC3 topology. The relevant playback paths are:

### Render system pin

- Copier host-input stage
- Peak volume stage
- Mixer input stage

### Render offload pin

- Copier
- Optional FX stage
- Peak volume stage
- Mixer input stage

### Render MFX

- Mixer output
- FX stage
- Mixer input

### Render EFX

- Mixer output
- Aria stage
- Optional FX stage
- Peak volume stage
- Mixer input

### Render link

- Mixer output
- Optional FXF stage
- Copier
- DMA output queue

This XML structure is equivalent in broad role to the FreeBSD host -> DSP processing -> link-output chain, but it is not a direct SOF widget graph and does not expose Linux/SOF component IDs or IPC commands in the XML.

## Controls and Format Information

The XML explicitly describes module types and queue types, including:

- `ePeakVolModule`
- `eMixOutModule`
- `eMixInModule`
- `eCopierModule`
- `eFxFModule`

No explicit textual mixer mute/switch control or SOF `SOF_TKN_COMP_FORMAT` value is present in the XML playback path.

The XML identifies queue roles such as `eEntryTypePath`, `eEntryTypeGeneral`, `eEntryTypeDma`, and `eEntryTypeDma` output on the render-link copier. It is therefore a Windows OED graph, not enough to recover SOF IPC control codes or link stream tags.

## IntcOED.sys Disassembly/Strings Findings

`IntcOED.sys` is AMD64 PE32+ and native kernel subsystem. Available tooling is `objdump`/`llvm-objdump` plus `strings`; no Ghidra executable was found.

Relevant PDB/source path strings expose:

- `OEFwHDAPath.cpp`
- `OEIpcProcessor.cpp`
- `OEFwPath.cpp`
- `OEFwNode.cpp`
- `OEGraph.cpp`
- `OERenderGraph.cpp`
- `m_SrcFormat`
- `m_DstFormat`
- `PCOEFwHDAPath`
- `IntcHdaCodecDevicePdo`

This proves that the Windows driver has separate HDA-path, IPC processor, source/destination format, and render graph implementations.

A bounded disassembly of OEFwHDAPath neighborhoods showed HDA path setup code building structures and constants, but string/RE alone did not yield an unambiguous SOF IPC command sequence or mixer control code. The following are not confirmed by this limited static extraction:

- Exact `COMP_NEW` command
- Exact `PIPE_NEW` command
- Exact `COMP_CONNECT` command
- Exact `PIPE_COMPLETE` command
- Exact `PCM_PARAMS` command
- Exact `TRIG_START` command
- Mixer/PGA control command code
- Mixer/PGA control type
- Mixer/PGA control index
- HDA stream tag or link DMA channel

## Constants That Could Be Established

Confirmed:

- Tiger Lake PCI device ID: `8086:A0C8`
- OED firmware: `dsp_fw_tgl_release.bin`
- OED topology binary: `IntcOEDTopology.oec`
- OED topology XML: `IntcOEDTopology.xml`
- OED service driver: `IntcOED.sys`
- Audio bus driver: `IntcAudioBus.sys`

Not established by the bounded static extraction:

- SOF IPC3 control command codes
- Mixer/PGA control index and switch/volume values
- HDA link stream tag/channel
- Gateway DMA parameters
- SOF frame format enum values used by Windows IPC

## Comparison with FreeBSD Driver

### Component Chain

The Windows XML uses render-path stages, not the SOF IPC3 widget names. The structural render chain is conceptually compatible with host-copy -> peak volume -> mix-out/mix-in -> link copier. It does not prove an exact one-to-one SOF component chain.

### Mixer/PGA Control

The XML exposes peak-volume and mix-out/mix-in modules, but no textual mixer mute control or post-create control sequence is visible in XML.

The Windows binary contains an IPC processor and OEFwNode implementation, but the bounded disassembly did not establish that it sends an extra mixer-control IPC after component creation. This remains unconfirmed rather than confirmed missing.

### Format Conversion

The binary contains source/destination format members, and the XML has copier modules, but the bounded static extraction did not establish whether Windows uses S16, S24_4LE, or S32 at its SOF HDA playback boundary.

### Link DMA

The Windows XML describes a link-host render path and DMA output queue. It does not expose the FreeBSD driver's `link_dma_ch=1`, host stream tag 1, SD7, LLP, or HDA codec format constants in a directly readable form.

## Working Hypothesis for FreeBSD

The Windows package establishes that a validated Windows TGL implementation exists for this PCI ID and that it has separate OED graph, HDA path, format source/destination, and IPC processor layers.

It does **not** provide enough unambiguous static evidence to conclude that the FreeBSD driver is missing:

- a mixer input unmute IPC,
- a cross-pipeline COMP_CONNECT edge,
- an S24/S32 format conversion stage,
- or a specific link DMA parameter.

The strongest actionable reference is the topology architecture: Windows separates render processing into peak-volume/mixer stages and uses a link-path copier/DMA output stage. The FreeBSD chain has analogous components and already sends the complete playback graph plus PIPE_COMPLETE.

## Source Inspection Notes

The FreeBSD playback chain remains:

- PCM0P -> BUF30.0 -> PGA30.0 -> BUF30.1 -> MIXER1.0 -> BUF1.0 -> PGA1.0 -> BUF1.1 -> HDA0.OUT

The reference package does not invalidate that chain by a directly readable topology mismatch. It does not resolve the frozen host_posn, LLP, or SD7 positions.
