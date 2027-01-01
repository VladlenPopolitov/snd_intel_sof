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
    assert(sof_dmic_percent_to_gain(&sc, 1) == sof_dmic_db_to_gain(20));
    assert(sof_dmic_percent_to_gain(&sc, 50) == sof_dmic_db_to_gain(1000));
    assert(sof_dmic_percent_to_gain(&sc, 75) == sof_dmic_db_to_gain(1500));
    assert(sof_dmic_percent_to_gain(&sc, 100) == 0x000a0000);
    assert(sof_dmic_percent_to_gain(&sc, 101) == 0x000a0000);
    for (percent = 0; percent <= 100; percent++) {
        uint32_t gain = sof_dmic_percent_to_gain(&sc, percent);
        assert(gain >= previous);
        previous = gain;
    }
    sc.dmic_gain_steps = 80;
    assert(sof_dmic_percent_to_gain(&sc, 100) == 0x000a0000);
    sc.dmic_gain_steps = 90;
    assert(sof_dmic_percent_to_gain(&sc, 100) == 0x000a0000);
    sc.dmic_gain_min_db = -500;
    sc.dmic_gain_steps = 10;
    assert(sof_dmic_percent_to_gain(&sc, 1) == sof_dmic_db_to_gain(20));
    assert(sof_dmic_percent_to_gain(&sc, 100) == sof_dmic_db_to_gain(500));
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
    message_start = source.index("struct sof_dmic_gain_msg {")
    message_end = source.index("\nstruct sof_parsed_widget {", message_start)
    gain_start = source.index("int\nsof_ipc_set_dmic_gain(")
    gain_end = source.index("\nstatic void\nsof_apply_vendor_token(", gain_start)
    mirror_harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#ifndef __packed
#define __packed __attribute__((packed))
#endif
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define SOF_TPLG_PGA_MAX_VOL 65536U
#define SOF_IPC_MAX_CHANNELS 8
#define SOF_IPC_GLB_COMP_MSG 0x10000000U
#define SOF_IPC_COMP_SET_VALUE 0x10000U
#define SOF_CTRL_TYPE_VALUE_CHAN_SET 1U
#define SOF_CTRL_CMD_VOLUME 0U
#define SOF_DBG(...) ((void)0)
struct sof_ipc_cmd_hdr { uint32_t size, cmd; };
struct sof_ipc_reply { struct sof_ipc_cmd_hdr hdr; int32_t error; };
struct sof_ipc_host_buffer { uint32_t dummy[8]; };
struct sof_softc {
    int32_t dmic_gain_min_db;
    uint32_t dmic_gain_step_db, dmic_gain_steps, dmic_gain_max;
    uint32_t dmic_pga_comp_id, dmic_channels, hda_in_pga_comp_id;
    bool dsp_ready, hda_cap_ready;
};
""" + source[message_start:message_end] + r"""
static struct sof_dmic_gain_msg sent[2];
static int calls, fail_at;
static int sof_ipc_tx(struct sof_softc *sc, const void *message, size_t length,
    void *reply, size_t reply_length)
{
    (void)sc; (void)reply; (void)reply_length;
    assert(calls < 2 && length <= sizeof(sent[0]));
    memset(&sent[calls], 0, sizeof(sent[calls]));
    memcpy(&sent[calls], message, length);
    calls++;
    return calls == fail_at ? EIO : 0;
}
""" + functions + source[gain_start:gain_end] + r"""
int main(void)
{
    struct sof_softc sc = { .dmic_gain_min_db = -5000, .dmic_gain_step_db = 100,
        .dmic_gain_steps = 70, .dmic_gain_max = 0x000a0000,
        .dmic_pga_comp_id = 4, .dmic_channels = 4,
        .hda_in_pga_comp_id = 204, .dsp_ready = true, .hda_cap_ready = true };
    assert(sof_ipc_set_dmic_gain(&sc, 0, 100) == 0);
    assert(calls == 2 && sent[0].comp_id == 4 && sent[0].num_elems == 4);
    assert(sent[1].comp_id == 204 && sent[1].num_elems == 2);
    assert(sent[0].chanv[1].value == 0x000a0000);
    assert(sent[1].chanv[0].value == 0 && sent[1].chanv[1].value == 0x0003fb28);
    calls = 0; sc.hda_cap_ready = false;
    assert(sof_ipc_set_dmic_gain(&sc, 75, 75) == 0 && calls == 1);
    calls = 0; fail_at = 1; sc.hda_cap_ready = true;
    assert(sof_ipc_set_dmic_gain(&sc, 75, 75) == EIO && calls == 1);
    calls = 0; fail_at = 2;
    assert(sof_ipc_set_dmic_gain(&sc, 75, 75) == EIO && calls == 2);
    return 0;
}
"""
    binary = pathlib.Path(directory) / "test_hda_gain_mirror"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=mirror_harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS DMIC gain conversion")
print("PASS HDA capture PGA gain mirroring")
