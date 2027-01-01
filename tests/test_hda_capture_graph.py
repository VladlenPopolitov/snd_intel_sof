#!/usr/bin/env python3

import pathlib
import subprocess
import tempfile


root = pathlib.Path(__file__).resolve().parent.parent
source = (root / "sof_ipc.c").read_text()
definitions = source[source.index("struct sof_host_new_msg {"):
                     source.index("\nstatic bool\nsof_parse_effect_control(")]
builders = source[source.index("static size_t\nsof_init_comp_hdr("):
                  source.index("\nstruct sof_hda_capture_path {")]
path_type = source[source.index("struct sof_hda_capture_path {"):
                   source.index("\nstatic int\nsof_find_hda_capture_path(")]
graph = source[source.index("void\nsof_hda_capture_graph_free("):
               source.index("\nint\nsof_tplg_init(")]
harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#define BIT(value) (1U << (value))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#include <ipc/header.h>
#include <ipc/topology.h>
#include <ipc/stream.h>
#include <ipc/dai.h>
#ifndef __packed
#define __packed __attribute__((packed))
#endif
#define SOF_EFFECT_PAYLOAD_MAX 128
#define SOF_HDA_CAPTURE_PATH_MAX 16
#define SOF_TPLG_NAME_LEN 44
#define SOF_PROCESS_EQIIR 2
#define SOF_TPLG_XRUN_LIMIT_US 1000U
#define SND_SOC_TPLG_DAPM_PGA 4
#define SND_SOC_TPLG_DAPM_AIF_OUT 12
#define SND_SOC_TPLG_DAPM_DAI_IN 14
#define SND_SOC_TPLG_DAPM_BUFFER 16
#define SND_SOC_TPLG_DAPM_EFFECT 18
#define SOF_DBG(...) ((void)0)
#define SOF_INFO(...) ((void)0)
#define device_printf(...) ((void)0)
struct sof_softc {
    uint32_t hda_cap_ids[16];
    bool hda_cap_is_buffer[16];
    uint32_t hda_cap_count, hda_cap_pipe_comp_id, hda_cap_pipe_id;
    uint32_t hda_cap_host_comp_id, hda_cap_dai_comp_id, hda_in_pga_comp_id;
    uint32_t dmic_gain_max;
    bool hda_cap_pipe_created, hda_cap_dai_configured;
};
""" + definitions + builders + path_type + r"""
static bool live[256];
static unsigned calls, fail_at;
static int sof_ipc_tx(struct sof_softc *sc, const void *message, size_t length,
    void *reply, size_t reply_length)
{
    const struct sof_ipc_cmd_hdr *header = message;
    uint32_t id;
    (void)sc; (void)length;
    memset(reply, 0, reply_length);
    if (++calls == fail_at)
        return EIO;
    if (header->cmd == (SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_PIPE_NEW)) {
        id = ((const struct sof_ipc_pipe_new *)message)->comp_id;
        assert(id < 256 && !live[id]);
        live[id] = true;
    } else if (header->cmd == (SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW) ||
               header->cmd == (SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_BUFFER_NEW)) {
        id = ((const struct sof_ipc_comp *)message)->id;
        assert(id < 256 && !live[id]);
        live[id] = true;
    } else if (header->cmd == (SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_FREE) ||
               header->cmd == (SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_BUFFER_FREE) ||
               header->cmd == (SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_PIPE_FREE)) {
        id = ((const struct sof_ipc_free *)message)->id;
        assert(id < 256 && live[id]);
        live[id] = false;
    }
    return 0;
}
""" + graph + r"""
int main(void)
{
    struct sof_parsed_widget widgets[8] = {0};
    struct sof_hda_capture_path path = {0};
    struct sof_softc sc;
    unsigned index, failure;
    const uint32_t types[] = {14, 16, 18, 16, 4, 16, 12};
    for (index = 0; index < 7; index++) {
        widgets[index].tplg_id = types[index];
        widgets[index].pipe_id = 2;
        path.widgets[index] = &widgets[index];
    }
    widgets[0].dai_index = 1;
    widgets[2].effect_type = SOF_PROCESS_EQIIR;
    widgets[2].effect_payload_size = 88;
    widgets[7].pipe_id = 2;
    path.scheduler = &widgets[7];
    path.count = 7;
    for (failure = 1; failure <= 17; failure++) {
        memset(&sc, 0, sizeof(sc));
        memset(live, 0, sizeof(live));
        sc.dmic_gain_max = 0xa0000;
        calls = 0;
        fail_at = failure <= 16 ? failure : 0;
        if (failure <= 16) {
            assert(sof_hda_capture_graph_init(&sc, &path) == EIO);
        } else {
            assert(sof_hda_capture_graph_init(&sc, &path) == 0);
            assert(sc.hda_cap_host_comp_id == 206 && sc.hda_in_pga_comp_id == 204);
            sof_hda_capture_graph_free(&sc);
        }
        assert(!sc.hda_cap_pipe_created && sc.hda_cap_count == 0);
        for (index = 0; index < 256; index++)
            assert(!live[index]);
    }
    memset(&sc, 0, sizeof(sc));
    memset(live, 0, sizeof(live));
    calls = 0; fail_at = 0;
    assert(sof_hda_capture_graph_init(&sc, &path) == 0);
    fail_at = calls + 2;
    sof_hda_capture_graph_free(&sc);
    assert(sc.hda_cap_pipe_created && live[206] && live[205] && live[250]);
    fail_at = 0;
    sof_hda_capture_graph_free(&sc);
    assert(!sc.hda_cap_pipe_created && sc.hda_cap_count == 0);
    for (index = 0; index < 256; index++)
        assert(!live[index]);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "test_hda_capture_graph"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-Wno-address-of-packed-member", "-I", str(root / "vendor"),
                    "-DCONFIG_IPC_MAJOR_3=1", "-DCONFIG_IPC_MAJOR_4=0",
                    "-x", "c", "-", "-o", str(binary)],
                   input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS HDA capture graph construction and IPC failure rollback")