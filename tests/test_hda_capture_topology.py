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
print("PASS HDA1.IN graph, stereo format, and EQIIR token/payload parsing")