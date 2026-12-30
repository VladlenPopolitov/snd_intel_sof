#!/usr/bin/env python3

import pathlib
import subprocess
import tempfile


source = (pathlib.Path(__file__).resolve().parent.parent / "sof_ipc.c").read_text()
start = source.index("static uint32_t\nsof_dmic_db_to_gain(")
end = source.index("\nint\nsof_ipc_set_dmic_gain(", start)
functions = source[start:end]

harness = r"""
#include <assert.h>
#include <stdint.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define SOF_TPLG_PGA_MAX_VOL 65536U
struct sof_softc {
    int32_t dmic_gain_min_db;
    uint32_t dmic_gain_step_db;
    uint32_t dmic_gain_steps;
};
""" + functions + r"""
int main(void)
{
    struct sof_softc sc = { -5000, 100, 70 };
    uint32_t previous = 0;
    unsigned percent;

    assert(sof_dmic_percent_to_gain(&sc, 0) == 0);
    assert(sof_dmic_percent_to_gain(&sc, 50) == 0x00002d86);
    assert(sof_dmic_percent_to_gain(&sc, 75) == 0x0001699c);
    assert(sof_dmic_percent_to_gain(&sc, 100) == 0x000a0000);
    assert(sof_dmic_percent_to_gain(&sc, 101) == 0x000a0000);
    for (percent = 0; percent <= 100; percent++) {
        uint32_t gain = sof_dmic_percent_to_gain(&sc, percent);
        assert(gain >= previous);
        previous = gain;
    }
    sc.dmic_gain_steps = 80;
    assert(sof_dmic_percent_to_gain(&sc, 100) == 2072430);
    sc.dmic_gain_steps = 90;
    assert(sof_dmic_percent_to_gain(&sc, 100) == 6553600);
    sc.dmic_gain_step_db = 0;
    assert(sof_dmic_percent_to_gain(&sc, 0) == 0);
    assert(sof_dmic_percent_to_gain(&sc, 100) == 65536);
    return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "test_dmic_gain"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS DMIC gain conversion")
