#!/usr/bin/env python3

import ctypes
import pathlib
import struct
import subprocess
import tempfile


source = (pathlib.Path(__file__).resolve().parent.parent / "sof_dsp.c").read_text()
start = source.index("#define SOF_NHLT_HEADER_SIZE")
end = source.index("\nuint8_t\nsof_nhlt_detect_dmic_channels", start)
parser = source[start:end]
start = source.index("static const char *\nsof_nhlt_topology_name(")
end = source.index("\nint\nsof_dsp_init(", start)
selection = source[start:end]


def endpoint(channels, link=2, direction=1, config=b"", capabilities=b""):
    formats = bytearray()
    for channel_count in channels:
        wave = bytearray(40)
        struct.pack_into("<H", wave, 2, channel_count)
        formats += wave + struct.pack("<I", len(capabilities)) + capabilities
    body = (struct.pack("<BBHHHIBBBI", link, 0, 0, 0, 0, 0, 0,
                        direction, 0, len(config)) + config +
            bytes([len(channels)]) + formats)
    return struct.pack("<I", len(body) + 4) + body


def table(*endpoints):
    return bytes(36) + bytes([len(endpoints)]) + b"".join(endpoints)


with tempfile.TemporaryDirectory() as directory:
    library = pathlib.Path(directory) / "nhlt.so"
    wrapper = ("#include <stdint.h>\n#include <stddef.h>\n#include <stdbool.h>\n#include <string.h>\n" + parser +
               "\nuint8_t parse(const uint8_t *p, size_t n) "
               "{ return sof_nhlt_parse(p, n); }\n"
               "size_t copy_config(const uint8_t *p, size_t n, unsigned c, "
               "uint8_t *out, size_t cap) "
               "{ return sof_nhlt_copy_dmic_config(p, n, c, out, cap, NULL); }\n")
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-shared",
                    "-fPIC", "-x", "c", "-", "-o", str(library)],
                   input=wrapper, text=True, check=True)
    compiled = ctypes.CDLL(str(library))
    parse = compiled.parse
    parse.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    parse.restype = ctypes.c_uint8
    copy_config = compiled.copy_config
    copy_config.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint,
                            ctypes.c_void_p, ctypes.c_size_t]
    copy_config.restype = ctypes.c_size_t

    def check(data, expected):
        buffer = ctypes.create_string_buffer(bytes(data))
        assert parse(buffer, len(data)) == expected

    for channels in (1, 2, 4):
        check(table(endpoint([channels])), channels)
    check(table(endpoint([1, 2, 4], config=b"abc", capabilities=b"payload")), 7)
    check(table(endpoint([4, 2])), 6)
    check(table(endpoint([2]), endpoint([1])), 3)
    check(table(endpoint([4], link=3), endpoint([2]), endpoint([1], direction=0)), 2)
    check(table(endpoint([3, 8])), 0)
    check(table(endpoint([])), 0)
    valid = table(endpoint([1, 2, 4], config=b"abc", capabilities=b"payload"))
    for length in range(len(valid)):
        check(valid[:length], 0)
    for position in (37, 37 + 19, 37 + 19 + 4 + 3 + 1 + 40):
        malformed = bytearray(valid)
        struct.pack_into("<I", malformed, position, 0xffffffff)
        check(malformed, 0)

    valid_config = bytearray(table(endpoint([2], config=b"endpoint", capabilities=b"dmic")))
    wave_offset = 37 + 19 + 4 + len(b"endpoint") + 1
    struct.pack_into("<I", valid_config, wave_offset + 4, 48000)
    struct.pack_into("<H", valid_config, wave_offset + 14, 32)
    output = ctypes.create_string_buffer(512)
    raw = ctypes.create_string_buffer(bytes(valid_config))
    assert copy_config(raw, len(valid_config), 2, output, len(output)) == 4
    assert output.raw[:4] == b"dmic"
    assert copy_config(raw, len(valid_config), 1, output, len(output)) == 0
    assert copy_config(raw, len(valid_config), 2, output, 3) == 0
    for length in range(len(valid_config)):
        assert copy_config(raw, length, 2, output, len(output)) == 0

    large_blob = bytes(range(256)) * 11 + bytes(range(232))
    assert len(large_blob) == 3048
    large_table = bytearray(table(endpoint([2], capabilities=large_blob)))
    wave_offset = 37 + 19 + 4 + 1
    struct.pack_into("<I", large_table, wave_offset + 4, 48000)
    struct.pack_into("<H", large_table, wave_offset + 14, 32)
    raw = ctypes.create_string_buffer(bytes(large_table))
    output = ctypes.create_string_buffer(4016)
    assert copy_config(raw, len(large_table), 2, output, len(output)) == 3048
    assert output.raw[:3048] == large_blob
    assert copy_config(raw, len(large_table), 2, output, 512) == 0

    harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
struct chip { const char *default_tplg; };
struct sof_softc { uint8_t nhlt_dmic_channels, nhlt_dmic_mask; struct chip *chip; int tplg_blob; int dev; };
static int calls, errors[3], notices;
static const char *attempts[3];
static int
sof_load_blob(struct sof_softc *sc, const char *name, const char *ext,
    int *blob)
{
    (void)sc; (void)ext; (void)blob;
    assert(calls < 3);
    attempts[calls] = name;
    return errors[calls++];
}
static int
device_printf(int dev, const char *format, const char *current, const char *next)
{
    (void)dev;
    assert(strcmp(format, "topology '%s' not found; trying '%s'\n") == 0);
    assert(strcmp(current, attempts[calls - 1]) == 0);
    assert(next != NULL);
    notices++;
    return 0;
}
""" + selection + r"""
static void
reset(int first, int second, int third)
{
    calls = notices = 0;
    errors[0] = first; errors[1] = second; errors[2] = third;
}

int main(void)
{
    struct chip chip = { "sof-hda-generic-2ch" };
    struct sof_softc sc = { 0, 0, &chip, 0, 0 };
    const char *name;
    unsigned channel;

    for (channel = 0; channel <= 4; channel++) {
        sc.nhlt_dmic_channels = channel;
        name = sof_nhlt_topology_name(&sc, NULL, false);
        assert(strcmp(name, channel == 1 ? "sof-hda-generic-1ch" :
            channel == 4 ? "sof-hda-generic-4ch" : chip.default_tplg) == 0);
        assert(strcmp(sof_nhlt_topology_name(&sc, "custom", true), "custom") == 0);
        assert(strcmp(sof_nhlt_topology_name(&sc, "", true), chip.default_tplg) == 0);
    }
    sc.nhlt_dmic_mask = 6;
    name = "unused";
    reset(ENOENT, 0, 0);
    assert(sof_load_topology(&sc, &name, false) == 0);
    assert(calls == 2 && notices == 1 && strcmp(attempts[0], "sof-hda-generic-4ch") == 0);
    assert(strcmp(attempts[1], "sof-hda-generic-2ch") == 0 && strcmp(name, attempts[1]) == 0);
    sc.nhlt_dmic_mask = 3;
    reset(ENOENT, 0, 0);
    assert(sof_load_topology(&sc, &name, false) == 0);
    assert(calls == 2 && notices == 1 && strcmp(attempts[0], "sof-hda-generic-2ch") == 0);
    assert(strcmp(attempts[1], "sof-hda-generic-1ch") == 0 && strcmp(name, attempts[1]) == 0);
    sc.nhlt_dmic_mask = 7;
    reset(ENOENT, ENOENT, 0);
    assert(sof_load_topology(&sc, &name, false) == 0);
    assert(calls == 3 && notices == 2 && strcmp(attempts[0], "sof-hda-generic-4ch") == 0);
    assert(strcmp(attempts[1], "sof-hda-generic-2ch") == 0 && strcmp(attempts[2], "sof-hda-generic-1ch") == 0);
    sc.nhlt_dmic_mask = 2;
    reset(ENOENT, 0, 0);
    assert(sof_load_topology(&sc, &name, false) == ENOENT && calls == 1 && notices == 0);
    assert(strcmp(attempts[0], "sof-hda-generic-2ch") == 0);
    sc.nhlt_dmic_mask = 0;
    reset(ENOENT, 0, 0);
    assert(sof_load_topology(&sc, &name, false) == ENOENT && calls == 1 && notices == 0);
    assert(strcmp(attempts[0], chip.default_tplg) == 0);
    sc.nhlt_dmic_mask = 3;
    reset(ENOENT, EIO, 0);
    assert(sof_load_topology(&sc, &name, false) == EIO && calls == 2);
    assert(strcmp(name, "sof-hda-generic-1ch") == 0);
    name = "sof-hda-generic-4ch";
    reset(ENOENT, 0, 0);
    assert(sof_load_topology(&sc, &name, true) == ENOENT && calls == 1 && notices == 0);
    assert(strcmp(attempts[0], "sof-hda-generic-4ch") == 0);
    reset(EIO, 0, 0);
    assert(sof_load_topology(&sc, &name, false) == EIO && calls == 1 && notices == 0);
    return 0;
}
"""
    binary = pathlib.Path(directory) / "selection"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)

print("PASS NHLT parser and topology selection")