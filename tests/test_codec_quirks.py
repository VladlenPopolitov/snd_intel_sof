#!/usr/bin/env python3

import pathlib
import subprocess
import tempfile

source = (pathlib.Path(__file__).resolve().parent.parent / "sof_codec_quirks.c").read_text()
source = source.replace('#include "sof.h"', '')
harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define nitems(a) (sizeof(a) / sizeof((a)[0]))
#define DELAY(n) assert((n) == 20000)
#define SOF_INFO(...) ((void)0)
#define SOF_TRACE(...) ((void)0)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
enum sof_codec_quirk_stage { SOF_CODEC_QUIRK_PROBE, SOF_CODEC_QUIRK_JACK_UPDATE, SOF_CODEC_QUIRK_RESUME };
struct sof_softc;
struct sof_codec_quirk { uint32_t codec_id, subsys_id; const char *name;
    int (*apply)(struct sof_softc *, enum sof_codec_quirk_stage, bool); };
struct sof_softc { int dev; struct { uint8_t mic_codec, mic_pin; uint32_t mic_codec_id,
    mic_subsys_id, mic_coefficient; bool mic_auto_detected; } codec; };
int sof_codec_quirks = 1;
int sof_debug = 2;
static uint16_t registers[256];
static uint8_t selected;
static unsigned calls;
static uint16_t pin_amp, mixer_input1, mixer_input2;
static uint8_t pin_control;
static int device_printf(int dev, const char *fmt, ...)
{ (void)dev; (void)fmt; return 0; }
static int sof_hda_codec_verb(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint16_t verb, uint8_t payload, uint32_t *response)
{
    uint16_t value = ((verb & 0xff) << 8) | payload;
    (void)sc; (void)addr; calls++;
    if ((nid == 0x19 || nid == 0x1a) && verb == 0xf07) { *response = 0x24; return 0; }
    if (nid == 0x1a && verb == 0xf00 && payload == 0x0d) { *response = 3U << 8; return 0; }
    if (nid == 0x1a && verb == 0x707) { pin_control = payload; return 0; }
    if (nid == 0x1a && (verb >> 8) == 3) { pin_amp = value; return 0; }
    if ((nid == 0x19 || nid == 0x1a || nid == 0x08 || nid == 0x23) && (verb >> 8) == 0xb) { *response = 0; return 0; }
    if (nid == 0x23 && (verb >> 8) == 3) {
        if ((value & 0x0f00) == 0x0100) mixer_input1 = value;
        else if ((value & 0x0f00) == 0x0200) mixer_input2 = value;
        else assert(0);
        return 0;
    }
    assert(nid == 0x20);
    if ((verb >> 8) == 5) selected = value;
    else if ((verb >> 8) == 4) registers[selected] = value;
    else if ((verb >> 8) == 12) *response = registers[selected];
    else assert(0);
    return 0;
}
""" + source + r"""
int main(void)
{
    struct sof_softc sc = {0};
    sc.codec.mic_codec_id = 0x10ec0255;
    sc.codec.mic_subsys_id = 0x1e26711a;
    registers[0x49] = 0x0149;
    registers[0x46] = 0x0404;
    assert(sof_codec_quirk_run(&sc, SOF_CODEC_QUIRK_PROBE, false) == 0);
    assert(registers[0x46] == 0x3404 && registers[0x49] == 0x0149);
    registers[0x46] = 0x0081;
    assert(sof_codec_quirk_run(&sc, SOF_CODEC_QUIRK_RESUME, false) == 0);
    assert(registers[0x46] == 0x3081 && registers[0x49] == 0x0149);
    registers[0x46] = 0x3404;
    assert(sof_codec_quirk_run(&sc, SOF_CODEC_QUIRK_JACK_UPDATE, true) == 0);
    assert(registers[0x45] == 0xd089 && sc.codec.mic_auto_detected);
    registers[0x46] = 0x3430;
    assert(sof_codec_quirk_run(&sc, SOF_CODEC_QUIRK_JACK_UPDATE, true) == 0);
    assert(sc.codec.mic_auto_detected);
    assert(sof_codec_quirk_run(&sc, SOF_CODEC_QUIRK_JACK_UPDATE, false) == 0);
    assert(registers[0x45] == 0x5089 && !sc.codec.mic_auto_detected);
    assert(sof_codec_quirk_run(&sc, SOF_CODEC_QUIRK_JACK_UPDATE, true) == 0);
    assert(pin_control == 0x24 && pin_amp == 0x7001);
    assert(mixer_input1 == 0x7180 && mixer_input2 == 0x7200);
    assert(sc.codec.mic_pin == 0x1a);
    calls = 0; sof_codec_quirks = 0;
    assert(sof_codec_quirk_run(&sc, SOF_CODEC_QUIRK_PROBE, false) == 0 && calls == 0);
    sof_codec_quirks = 1; sc.codec.mic_subsys_id = 1;
    assert(sof_codec_quirk_run(&sc, SOF_CODEC_QUIRK_PROBE, false) == 0 && calls == 0);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "codec_quirks"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS Fujitsu ALC255 quirk dispatch and coefficients")