# Realtek ALC255 (`0x1e26711a`) Combo-Jack & `HDA1.IN` Hardware Probe

Hardware probe findings collected on Fujitsu Tiger Lake-LP (`8086:a0c8`, Realtek `ALC255` `0x10ec:0x0255`, `subsys=0x1e26711a`) with `sof-hda-generic-2ch.tplg`:

## 1. Codec 0 Pin & ADC Candidate Matrix

* **ADC paths:** `ADC 0x08` connects via mixer `0x23`, and `ADC 0x09` connects via mixer `0x22`, to pins `0x18`–`0x1b`.
* **Static pin defaults:** Pins `0x18`–`0x1b` all report `Config default = 0x411111f0` (`port_conn = 1`, disconnected in BIOS defaults). The connected headset microphone pin and any required vendor-specific retasking remain unverified.

| Pin NID | Widget Caps | Pin Caps | Config Default | Pin Sense (Plugged / Unplugged) | Role |
|---|---|---|---|---|---|
| `0x18` | `0x0040048b` | `0x00003724` | `0x411111f0` | `0x00000000` / `0x00000000` | Candidate mic pin (unretasked) |
| `0x19` | `0x0040048b` | `0x00003724` | `0x411111f0` | `0x00000000` / `0x00000000` | Candidate mic pin (unretasked) |
| `0x1a` | `0x0040048b` | `0x00003724` | `0x411111f0` | `0x00000000` / `0x00000000` | Candidate mic pin (unretasked) |
| `0x1b` | `0x0040058f` | `0x0001373c` | `0x411111f0` | `0x80000000` / `0x80000000` | Candidate mic pin (sense always high) |
| `0x21` | `0x0040058d` | `0x0001001c` | `0x04211020` | `0x80000000` / `0x00000000` | Active 3.5 mm headphone output |

## 2. Realtek Vendor Coefficients (`NID 0x20`)

| COEF Index | Headset Plugged | Unplugged | Notes |
|---|---|---|---|
| `0x45` | `0x5089` | `0x5089` | Unchanged |
| `0x46` | `0x3434` | `0x3404` | Bits `0x0030` asserted when jack plugged |
| `0x48` | `0xd049` | `0xd049` | Unchanged |
| `0x49` | `0x0049` | `0x0049` | Unchanged |
| `0x4a` | `0x3dc0` | `0x3dc0` | Unchanged |
| `0x4b` | `0x5555` | `0x5555` | Unchanged |

## 3. Topology HDA Capture Pipeline (`sof-hda-generic-2ch.tplg`)

* **Pipeline 2:** `HDA1.IN` (`dai_index = 1`) $\rightarrow$ `BUF2.2` (768 B) $\rightarrow$ `EQIIR2.0` $\rightarrow$ `BUF2.1` (768 B) $\rightarrow$ `PGA2.0` $\rightarrow$ `BUF2.0` (768 B) $\rightarrow$ `PCM0C` (host capture).
* **HDA stream format:** `0x0041` encodes 48 kHz, 32-bit stereo; `0x0043` encodes four channels.
* **Status:** The graph is present in the topology but not instantiated by the driver. ADC routing, SD1 DMA, headset mic detection, and switching remain unverified. A plugged/unplugged coefficient change alone does not distinguish a headset microphone from 3-pole headphones.
