#!/usr/bin/env python3

import pathlib
import subprocess
import tempfile


source = (pathlib.Path(__file__).resolve().parent.parent / "sof_hda_codec.c").read_text()
start = source.index("static int\nsof_codec_connection_index(")
end = source.index("\nstatic int\nsof_hda_codec_walk(", start)
connections = source[start:end]
start = source.index("void\nsof_hda_codec_set_mic_gain(")
end = source.index("\nstatic void\nsof_hda_jack_task(", start)
gain = source[start:end]

harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#define HDA_GET_PARAMETER 0xf00
#define HDA_PARAM_WIDGET_CAPS 9
#define HDA_PARAM_CONNECTION_LENGTH 14
#define HDA_GET_CONNECTION_LIST 0xf02
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define mtx_lock(mutex) ((void)(mutex))
#define mtx_unlock(mutex) ((void)(mutex))
#define SOF_TRACE(...) ((void)0)
struct sof_hda_codec { bool mic_available; uint8_t mic_codec, mic_adc, mic_adc_max_step; int route_mtx; };
struct sof_softc { struct sof_hda_codec codec; int dev; };
static uint32_t connection_length, connection_entries[2], widget_caps = 0x100;
static uint8_t adc_values[2];
static unsigned writes;
static int
sof_hda_codec_verb(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint16_t verb, uint8_t payload, uint32_t *response)
{
    (void)sc; (void)addr; (void)nid;
    if (verb == HDA_GET_PARAMETER && payload == HDA_PARAM_WIDGET_CAPS)
        *response = widget_caps;
    else if (verb == HDA_GET_PARAMETER && payload == HDA_PARAM_CONNECTION_LENGTH)
        *response = connection_length;
    else if (verb == HDA_GET_CONNECTION_LIST)
        *response = connection_entries[payload / ((connection_length & 0x80) ? 2 : 4)];
    else return EINVAL;
    return 0;
}
static int
sof_codec_verb16(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint8_t verb, uint16_t payload, uint32_t *response)
{
    (void)sc; (void)addr; (void)nid;
    if (verb == 3) {
        unsigned channel = (payload & 0x2000) ? 0 : 1;
        adc_values[channel] = payload & 0xff;
        writes++;
    } else if (verb == 0xb) {
        *response = adc_values[(payload & 0x2000) ? 0 : 1];
    } else return EINVAL;
    return 0;
}
static int device_printf(int dev, const char *format, int error)
{ (void)dev; (void)format; (void)error; return 0; }
""" + connections + gain + r"""
int main(void)
{
    struct sof_softc sc = {0};
    unsigned index;
    connection_length = 7;
    connection_entries[0] = 0x1b1a1918;
    connection_entries[1] = 0x00120b1d;
    assert(sof_codec_connection_index(&sc, 0, 0x23, 0x19, &index) == 0 && index == 1);
    assert(sof_codec_connection_index(&sc, 0, 0x23, 0x12, &index) == 0 && index == 6);
    assert(sof_codec_connection_index(&sc, 0, 0x23, 0x20, &index) == ENOENT);
    connection_length = 2;
    connection_entries[0] = 0x00009b18;
    assert(sof_codec_connection_index(&sc, 0, 0x23, 0x1b, &index) == 0 && index == 3);
    connection_length = 0x82;
    connection_entries[0] = 0x801b0018;
    assert(sof_codec_connection_index(&sc, 0, 0x23, 0x19, &index) == 0 && index == 1);
    connection_length = 1;
    connection_entries[0] = 0x99;
    assert(sof_codec_connection_index(&sc, 0, 0x23, 0x19, &index) == EINVAL);
    widget_caps = 0;
    assert(sof_codec_connection_index(&sc, 0, 0x23, 0x19, &index) == ENOENT);
    sof_hda_codec_set_mic_gain(&sc, 0, 75);
    assert(writes == 0);
    sc.codec.mic_available = true;
    sc.codec.mic_adc_max_step = 0x3f;
    sof_hda_codec_set_mic_gain(&sc, 0, 75);
    assert(writes == 2 && adc_values[0] == 0x80 && adc_values[1] == 0x2f);
    sof_hda_codec_set_mic_gain(&sc, 100, 255);
    assert(adc_values[0] == 0x3f && adc_values[1] == 0x3f);
    return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "test_headset_codec"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS headset codec connection and gain checks")