#!/usr/bin/env python3

import pathlib
import ctypes
import struct
import subprocess
import sys
import tempfile


path = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else
                    "/boot/firmware/sof-hda-generic-2ch.tplg")
data = path.read_bytes()
offset = 0
edges = set()
while offset + 36 <= len(data):
    header = struct.unpack_from("<9I", data, offset)
    magic, _, _, kind, header_size, _, payload_size, index, count = header
    start = offset + header_size
    end = start + payload_size
    if magic != 0x41536f43 or header_size < 36 or end > len(data):
        raise ValueError(f"invalid topology section at {offset:#x}")
    if kind == 4 and index == 2:
        if count * 132 > payload_size:
            raise ValueError("truncated pipeline 2 graph")
        for item in range(count):
            sink, _, source = struct.unpack_from("<44s44s44s", data,
                                                 start + item * 132)
            decode = lambda value: value.split(b"\0", 1)[0].decode("ascii")
            edges.add((decode(source), decode(sink)))
    offset = end

path = ["HDA1.IN", "BUF2.2", "EQIIR2.0", "BUF2.1", "PGA2.0", "BUF2.0", "PCM0C"]
assert all(edge in edges for edge in zip(path, path[1:])), edges
assert (0x0040 | (2 - 1)) == 0x0041

source = (pathlib.Path(__file__).resolve().parent.parent / "sof_ipc.c").read_text()
start = source.index("static void\nsof_parse_widget_tokens(")
end = source.index("\n/* Extract DMIC DAI", start)
parser = source[start:end]
harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define SOF_UUID_SIZE 16
#define SOF_TKN_COMP_UUID 405
#define SOF_TKN_DAI_TYPE 154
#define SOF_TKN_PROCESS_TYPE 900
#define SOF_DAI_INTEL_HDA 3
#define SOF_PROCESS_EQIIR 2
#define SND_SOC_TPLG_TUPLE_TYPE_UUID 0
#define SND_SOC_TPLG_TUPLE_TYPE_STRING 1
#define SND_SOC_TPLG_TUPLE_TYPE_BOOL 2
#define SND_SOC_TPLG_TUPLE_TYPE_WORD 4
#define SND_SOC_TPLG_TUPLE_TYPE_SHORT 5
struct snd_soc_tplg_vendor_array { uint32_t size, type, num_elems; };
struct snd_soc_tplg_vendor_uuid_elem { uint32_t token; uint8_t uuid[16]; };
struct snd_soc_tplg_vendor_string_elem { uint32_t token; char string[44]; };
struct snd_soc_tplg_vendor_value_elem { uint32_t token, value; };
struct sof_parsed_widget { uint8_t uuid[16]; bool has_uuid; uint32_t dai_type, effect_type; };
static void sof_apply_vendor_token(struct sof_parsed_widget *widget,
    uint32_t token, uint32_t value, int *pdm)
{ (void)widget; (void)token; (void)value; (void)pdm; }
""" + parser + r"""
int main(void)
{
    struct {
        struct snd_soc_tplg_vendor_array array;
        struct snd_soc_tplg_vendor_string_elem element;
    } token = { { sizeof(token), SND_SOC_TPLG_TUPLE_TYPE_STRING, 1 },
        { SOF_TKN_PROCESS_TYPE, "EQIIR" } };
    struct sof_parsed_widget widget = {0};
    sof_parse_widget_tokens(&widget, (const uint8_t *)&token, sizeof(token));
    assert(widget.effect_type == SOF_PROCESS_EQIIR);
    widget.effect_type = 0;
    token.element.token = SOF_TKN_DAI_TYPE;
    sof_parse_widget_tokens(&widget, (const uint8_t *)&token, sizeof(token));
    assert(widget.effect_type == 0 && widget.dai_type == 0);
    token.element.token = SOF_TKN_PROCESS_TYPE;
    sof_parse_widget_tokens(&widget, (const uint8_t *)&token, sizeof(token) - 1);
    assert(widget.effect_type == 0);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "test_effect_token"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)

    struct_start = source.index("struct sof_tplg_bytes_control {")
    struct_end = source.index("\n/* Helper wrappers", struct_start)
    parse_start = source.index("static bool\nsof_parse_effect_control(")
    parse_end = source.index("\nstatic int\nsof_ipc_tx_locked(", parse_start)
    payload_harness = ("#include <stdbool.h>\n#include <stdint.h>\n"
                       "#include <stddef.h>\n#include <string.h>\n"
                       "#ifndef __packed\n#define __packed __attribute__((packed))\n#endif\n" +
                       source[struct_start:struct_end] +
                       "\nstruct sof_parsed_widget { uint32_t effect_payload_size; "
                       "uint8_t effect_payload[128]; };\n" +
                       source[parse_start:parse_end] +
                       "\nint parse(const uint8_t *data, size_t length) { "
                       "struct sof_parsed_widget widget = {0}; "
                       "return sof_parse_effect_control(&widget, data, length) ? "
                       "(int)widget.effect_payload_size : -1; }\n")
    library = pathlib.Path(directory) / "test_effect.so"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-shared",
                    "-fPIC", "-x", "c", "-", "-o", str(library)],
                   input=payload_harness, text=True, check=True)
    parse = ctypes.CDLL(str(library)).parse
    parse.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    parse.restype = ctypes.c_int
    widget_pos = data.index(b"EQIIR2.0\0") - 8
    private_size = struct.unpack_from("<I", data, widget_pos + 128)[0]
    control_pos = widget_pos + 132 + private_size
    control = data[control_pos:control_pos + 360]
    assert parse(control, len(control)) == 88
    for length in range(len(control)):
        assert parse(control, length) == -1
    for position in (0, 4, 204, 236, 240, 248):
        malformed = bytearray(control)
        struct.pack_into("<I", malformed, position, 0xffffffff)
        assert parse(bytes(malformed), len(malformed)) == -1

    effect_start = source.index("struct sof_effect_new_msg {")
    effect_end = source.index("\nstruct sof_dmic_gain_msg", effect_start)
    builder_start = source.index("static size_t\nsof_init_comp_hdr(")
    builder_end = source.index("\nstruct sof_hda_capture_path {", builder_start)
    builder_harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <ipc/topology.h>
#ifndef __packed
#define __packed __attribute__((packed))
#endif
#define SOF_EFFECT_PAYLOAD_MAX 128
#define SOF_PROCESS_EQIIR 2
struct sof_parsed_widget {
    uint32_t comp_id, pipe_id, core, periods_sink, periods_source;
    uint32_t effect_type, effect_payload_size;
    uint8_t effect_payload[SOF_EFFECT_PAYLOAD_MAX], uuid[SOF_UUID_SIZE];
    bool has_uuid;
};
""" + source[effect_start:effect_end] + source[builder_start:builder_end] + r"""
int main(void)
{
    struct sof_effect_new_msg message;
    struct sof_parsed_widget widget = {0};
    size_t size;
    unsigned index;
    widget.comp_id = 207;
    widget.pipe_id = 2;
    widget.effect_type = SOF_PROCESS_EQIIR;
    widget.effect_payload_size = 88;
    widget.has_uuid = true;
    for (index = 0; index < 88; index++) widget.effect_payload[index] = index;
    for (index = 0; index < SOF_UUID_SIZE; index++) widget.uuid[index] = 0xa0 + index;
    size = sof_init_effect_msg(&message, &widget, 4);
    assert(size == sizeof(message.proc) + 88 + SOF_UUID_SIZE);
    assert(message.proc.comp.hdr.size == size && message.proc.comp.ext_data_length == SOF_UUID_SIZE);
    assert(message.proc.comp.type == SOF_COMP_EQ_IIR && message.proc.size == 88);
    assert(memcmp(message.data, widget.effect_payload, 88) == 0);
    assert(memcmp((const uint8_t *)&message + size - SOF_UUID_SIZE, widget.uuid, SOF_UUID_SIZE) == 0);
    widget.has_uuid = false;
    size = sof_init_effect_msg(&message, &widget, 4);
    assert(size == sizeof(message.proc) + 88 && message.proc.comp.ext_data_length == 0);
    widget.effect_payload_size = SOF_EFFECT_PAYLOAD_MAX + 1;
    assert(sof_init_effect_msg(&message, &widget, 4) == 0);
    return 0;
}
"""
    binary = pathlib.Path(directory) / "test_effect_message"
    vendor = pathlib.Path(__file__).resolve().parent.parent / "vendor"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-I", str(vendor),
                    "-DCONFIG_IPC_MAJOR_3=1", "-DCONFIG_IPC_MAJOR_4=0", "-x", "c",
                    "-", "-o", str(binary)], input=builder_harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)

    graph_start = source.index("struct sof_hda_capture_path {")
    graph_end = source.index("\nstatic int\nsof_playback_tplg_init(", graph_start)
    graph_harness = r"""
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#define SOF_HDA_CAPTURE_PATH_MAX 16
#define SOF_TPLG_NAME_LEN 44
#define SOF_PROCESS_EQIIR 2
#define SOF_DAI_INTEL_HDA 3
#define SOF_IPC_STREAM_CAPTURE 1
#define SND_SOC_TPLG_MAGIC 0x41536f43U
#define SND_SOC_TPLG_TYPE_DAPM_GRAPH 4
#define SND_SOC_TPLG_DAPM_DAI_IN 14
#define SND_SOC_TPLG_DAPM_AIF_OUT 12
#define SND_SOC_TPLG_DAPM_PGA 4
#define SND_SOC_TPLG_DAPM_BUFFER 16
#define SND_SOC_TPLG_DAPM_SCHEDULER 17
#define SND_SOC_TPLG_DAPM_EFFECT 18
struct snd_soc_tplg_hdr { uint32_t magic, abi, version, type, size, vendor_type, payload_size, index, count; };
struct snd_soc_tplg_dapm_graph_elem { char sink[44], control[44], source[44]; };
struct sof_parsed_widget {
    char name[44], sname[44];
    uint32_t tplg_id, pipe_id, dai_type, dai_index, direction, effect_type, effect_payload_size;
};
""" + source[graph_start:graph_end] + r"""
int walk(const uint8_t *base, size_t total, int no_scheduler)
{
    struct sof_parsed_widget widgets[] = {
        { .name="HDA1.IN", .tplg_id=14, .pipe_id=2, .dai_type=3, .dai_index=1, .direction=1 },
        { .name="BUF2.2", .tplg_id=16, .pipe_id=2 },
        { .name="EQIIR2.0", .tplg_id=18, .pipe_id=2, .effect_type=2, .effect_payload_size=88 },
        { .name="BUF2.1", .tplg_id=16, .pipe_id=2 },
        { .name="PGA2.0", .tplg_id=4, .pipe_id=2 },
        { .name="BUF2.0", .tplg_id=16, .pipe_id=2 },
        { .name="PCM0C", .tplg_id=12, .pipe_id=2 },
        { .name="PIPELINE.2.HDA1.IN", .sname="HDA1.IN", .tplg_id=17, .pipe_id=2 },
    };
    struct sof_hda_capture_path path;
    int err = sof_find_hda_capture_path(base, total, widgets,
        sizeof(widgets) / sizeof(widgets[0]) - (no_scheduler ? 1 : 0), &path);
    return err ? -err : (int)path.count;
}
"""
    library = pathlib.Path(directory) / "test_hda_graph.so"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-shared",
                    "-fPIC", "-x", "c", "-", "-o", str(library)],
                   input=graph_harness, text=True, check=True)
    walk = ctypes.CDLL(str(library)).walk
    walk.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int]
    walk.restype = ctypes.c_int

    def graph_data(pairs):
        payload = b"".join(struct.pack("<44s44s44s", sink.encode(), b"", src.encode())
                           for src, sink in pairs)
        return struct.pack("<9I", 0x41536f43, 0, 0, 4, 36, 0,
                           len(payload), 2, len(pairs)) + payload

    assert walk(data, len(data), 0) == 7
    assert walk(data, len(data), 1) < 0
    no_effect = graph_data([("HDA1.IN", "BUF2.1"), ("BUF2.1", "PGA2.0"),
                            ("PGA2.0", "BUF2.0"), ("BUF2.0", "PCM0C")])
    assert walk(no_effect, len(no_effect), 0) == 5
    cyclic = graph_data([("HDA1.IN", "BUF2.1"), ("BUF2.1", "PGA2.0"),
                         ("PGA2.0", "BUF2.1")])
    assert walk(cyclic, len(cyclic), 0) < 0
    branched = graph_data([("HDA1.IN", "BUF2.1"), ("HDA1.IN", "BUF2.2")])
    assert walk(branched, len(branched), 0) < 0
    adjacent_components = graph_data([("HDA1.IN", "PGA2.0")])
    assert walk(adjacent_components, len(adjacent_components), 0) < 0
    adjacent_buffers = graph_data([("HDA1.IN", "BUF2.1"),
                                   ("BUF2.1", "BUF2.2")])
    assert walk(adjacent_buffers, len(adjacent_buffers), 0) < 0
    for length in range(len(no_effect)):
        assert walk(no_effect, length, 0) < 0
print("PASS HDA1.IN graph walker, stereo format, EQIIR parsing and IPC3 framing")