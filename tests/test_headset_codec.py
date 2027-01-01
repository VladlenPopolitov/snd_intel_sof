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
start = source.index("static int\nsof_hda_codec_configure_mic(", source.index("static int\nsof_codec_amp("))
end = source.index("\nstatic int\nsof_hda_codec_configure(", start)
configure = source[start:end]
start = source.index("static int\nsof_hda_codec_update_jack(", source.index("static void\nsof_hda_codec_trace_mic("))
end = source.index("\nint\nsof_hda_codec_set_headset_mode(", start)
jack_update = source[start:end]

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
struct sof_hda_codec { bool mic_available; uint8_t mic_codec, mic_adc, mic_adc_zero_step, mic_adc_max_step; int route_mtx; };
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
    sc.codec.mic_adc_zero_step = 0x17;
    sc.codec.mic_adc_max_step = 0x35;
    sof_hda_codec_set_mic_gain(&sc, 0, 75);
    assert(writes == 2 && adc_values[0] == 0x80 && adc_values[1] == 0x2d);
    sof_hda_codec_set_mic_gain(&sc, 1, 1);
    assert(adc_values[0] == 0x17 && adc_values[1] == 0x17);
    sof_hda_codec_set_mic_gain(&sc, 100, 255);
    assert(adc_values[0] == 0x35 && adc_values[1] == 0x35);
    return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "test_headset_codec"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
    configure_harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#define HDA_GET_PARAMETER 0xf00
#define HDA_PARAM_WIDGET_CAPS 9
#define HDA_PARAM_PIN_CAPS 12
#define HDA_PARAM_INPUT_AMP_CAPS 13
#define HDA_PCM_48K_24BIT_STEREO 0x31
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define nitems(a) (sizeof(a) / sizeof((a)[0]))
#define SOF_INFO(...) ((void)0)
struct sof_hda_codec {
    bool mic_available;
    uint8_t mic_codec, mic_pin, mic_mixer, mic_adc, mic_adc_zero_step, mic_adc_max_step;
    uint32_t mic_codec_id;
};
struct sof_softc { struct sof_hda_codec codec; };
static uint32_t pin_amp_caps = (3U << 8), adc_amp_caps = (2U << 16) | (63U << 8) | 23U;
static unsigned pin_writes, pin_payload, adc_payload;
static int pin_error;
static int sof_hda_codec_verb(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint16_t verb, uint8_t param, uint32_t *response)
{
    (void)sc; (void)addr; (void)verb;
    if (param == HDA_PARAM_WIDGET_CAPS) *response = 0;
    else if (param == HDA_PARAM_PIN_CAPS) *response = 0x1020;
    else if (param == HDA_PARAM_INPUT_AMP_CAPS && nid == 0x19) {
        if (pin_error) return EIO;
        *response = pin_amp_caps;
    } else if (param == HDA_PARAM_INPUT_AMP_CAPS && nid == 0x08)
        *response = adc_amp_caps;
    else return EINVAL;
    return 0;
}
static int sof_codec_verb16(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint8_t verb, uint16_t payload, uint32_t *response)
{
    (void)sc; (void)addr;
    *response = 0;
    if (nid == 0x19 && verb == 3) { pin_writes++; pin_payload = payload; }
    if (nid == 0x08 && verb == 3) adc_payload = payload;
    if (nid == 0x08 && verb == 0xa) *response = HDA_PCM_48K_24BIT_STEREO;
    return 0;
}
static int sof_codec_power_d0(struct sof_softc *sc, uint8_t addr, uint8_t nid)
{ (void)sc; (void)addr; (void)nid; return 0; }
static int sof_codec_set8(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint16_t set, uint16_t get, uint8_t value, uint8_t mask)
{ (void)sc; (void)addr; (void)nid; (void)set; (void)get; (void)value; (void)mask; return 0; }
""" + configure + r"""
int main(void)
{
    struct sof_softc sc = {0};
    sc.codec.mic_codec_id = 0x10ec0255;
    assert(sof_hda_codec_configure_mic(&sc, 0, 1, 1) == 0);
    assert(pin_writes == 1 && pin_payload == 0x7002 && adc_payload == 0x7017);
    assert(sc.codec.mic_adc_zero_step == 23 && sc.codec.mic_adc_max_step == 53);
    assert(sc.codec.mic_available);
    pin_amp_caps = 1U << 8;
    adc_amp_caps = (3U << 16) | (40U << 8) | 23U;
    assert(sof_hda_codec_configure_mic(&sc, 0, 1, 1) == 0);
    assert(pin_writes == 2 && pin_payload == 0x7001);
    assert(sc.codec.mic_adc_zero_step == 23 && sc.codec.mic_adc_max_step == 40);
    pin_error = 1;
    assert(sof_hda_codec_configure_mic(&sc, 0, 1, 1) == EIO);
    sc.codec.mic_codec_id = 0x10ec0287;
    assert(sof_hda_codec_configure_mic(&sc, 0, 1, 1) == 0);
    assert(pin_writes == 2);
    return 0;
}
"""
    binary = pathlib.Path(directory) / "test_headset_configure"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=configure_harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
    detect_harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#define SOF_INFO(...) ((void)0)
#define MA_OWNED 0
#define mtx_assert(m, o) ((void)(m))
#define SOF_CODEC_QUIRK_JACK_UPDATE 1
#define atomic_load_acq_int(p) (*(p))
#define atomic_store_rel_int(p, v) (*(p) = (v))
struct sof_hda_codec {
    uint8_t mic_codec, hp_codec, hp_pin, pin_node, pin_codec;
    uint32_t mic_codec_id, mic_coefficient;
    bool hp_available, hp_presence, hp_plugged, jack_known;
    bool mic_available, mic_jack_known, mic_auto_detected;
    bool hp_stereo, hp_mute_available, pin_stereo, pin_mute_available;
    unsigned headset_mic_plugged;
    int headset_mic_mode, route_mtx;
};
struct sof_softc { struct sof_hda_codec codec; int dev; };
static uint32_t detection;
static bool plugged = true;
static unsigned calls, fail_at;
static int device_printf(int dev, const char *format, unsigned addr, int err)
{ (void)dev; (void)format; (void)addr; (void)err; return 0; }
static void sof_hda_codec_trace_mic(struct sof_softc *sc) { (void)sc; }
static int sof_codec_switch_pin(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    bool stereo, bool mute, bool active, bool headphone)
{ (void)sc; (void)addr; (void)nid; (void)stereo; (void)mute; (void)active; (void)headphone; return 0; }
static int sof_hda_codec_verb(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint16_t verb, uint8_t payload, uint32_t *response)
{
    (void)sc; (void)addr; (void)nid; (void)verb; (void)payload;
    *response = plugged ? 0x80000000U : 0;
    return 0;
}
static int sof_codec_quirk_run(struct sof_softc *sc, int stage, bool is_plugged)
{
    assert(stage == SOF_CODEC_QUIRK_JACK_UPDATE);
    if (++calls == fail_at) return EIO;
    sc->codec.mic_coefficient = detection;
    sc->codec.mic_auto_detected = is_plugged &&
        ((detection & 0x30) == 0x30 || (detection & 4) != 0);
    return 0;
}
""" + jack_update + r"""
int main(void)
{
    struct sof_softc sc = {0};
    sc.codec.hp_available = sc.codec.hp_presence = sc.codec.mic_available = true;
    sc.codec.mic_codec_id = 0x10ec0255;
    sc.codec.headset_mic_mode = -1;
    detection = 0x3434;
    assert(sof_hda_codec_update_jack(&sc) == 0);
    assert(sc.codec.headset_mic_plugged);
    detection = 0x3404;
    sc.codec.mic_jack_known = false;
    assert(sof_hda_codec_update_jack(&sc) == 0);
    assert(sc.codec.headset_mic_plugged);
    sc.codec.headset_mic_mode = 1;
    sc.codec.mic_jack_known = false;
    assert(sof_hda_codec_update_jack(&sc) == 0 && sc.codec.headset_mic_plugged);
    plugged = false;
    assert(sof_hda_codec_update_jack(&sc) == 0);
    assert(!sc.codec.headset_mic_plugged);
    plugged = true;
    fail_at = calls + 1;
    assert(sof_hda_codec_update_jack(&sc) == EIO);
    assert(!sc.codec.headset_mic_plugged);
    return 0;
}
"""
    binary = pathlib.Path(directory) / "test_alc255_detect"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=detect_harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS headset codec connection and gain checks")
print("PASS headset codec boost and capability configuration")
print("PASS ALC255 jack toggle and detection mask")