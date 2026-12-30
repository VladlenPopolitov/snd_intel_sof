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
    wrapper = ("#include <stdint.h>\n#include <stddef.h>\n" + parser +
               "\nuint8_t parse(const uint8_t *p, size_t n) "
               "{ return sof_nhlt_parse(p, n); }\n")
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-shared",
                    "-fPIC", "-x", "c", "-", "-o", str(library)],
                   input=wrapper, text=True, check=True)
    parse = ctypes.CDLL(str(library)).parse
    parse.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    parse.restype = ctypes.c_uint8

    def check(data, expected):
        buffer = ctypes.create_string_buffer(bytes(data))
        assert parse(buffer, len(data)) == expected

    for channels in (1, 2, 4):
        check(table(endpoint([channels])), channels)
    check(table(endpoint([1, 2, 4], config=b"abc", capabilities=b"payload")), 4)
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

    harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
struct chip { const char *default_tplg; };
struct sof_softc { uint8_t nhlt_dmic_channels; struct chip *chip; int tplg_blob; };
static int calls, first_error, second_error;
static int
sof_load_blob(struct sof_softc *sc, const char *name, const char *ext,
    const char *subdir, int *blob)
{
    (void)sc; (void)name; (void)ext; (void)subdir; (void)blob;
    return (++calls == 1 ? first_error : second_error);
}
#define SOF_INFO(...) ((void)0)
""" + selection + r"""
int main(void)
{
    struct chip chip = { "sof-hda-generic-2ch" };
    struct sof_softc sc = { 0, &chip, 0 };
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
    sc.nhlt_dmic_channels = 4;
    name = sof_nhlt_topology_name(&sc, NULL, false);
    calls = 0; first_error = ENOENT; second_error = 0;
    assert(sof_load_topology(&sc, &name, false) == 0);
    assert(calls == 2 && strcmp(name, chip.default_tplg) == 0);
    name = "sof-hda-generic-1ch";
    calls = 0; first_error = ENOENT; second_error = EIO;
    assert(sof_load_topology(&sc, &name, false) == EIO && calls == 2);
    name = "sof-hda-generic-4ch";
    calls = 0; first_error = ENOENT;
    assert(sof_load_topology(&sc, &name, true) == ENOENT && calls == 1);
    calls = 0; first_error = EIO;
    assert(sof_load_topology(&sc, &name, false) == EIO && calls == 1);
    name = chip.default_tplg;
    calls = 0; first_error = ENOENT;
    assert(sof_load_topology(&sc, &name, false) == ENOENT && calls == 1);
    return 0;
}
"""
    binary = pathlib.Path(directory) / "selection"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)

print("PASS NHLT parser and topology selection")