#!/usr/bin/env python3

import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parent.parent
source = (root / "sof_ipc4.c").read_text()
start = source.index("static int\nsof_ipc4_init_module(")
end = source.index("\nstatic int\nsof_ipc4_delete_module(", start)
harness = r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include "sof_ipc4.h"
#define SOF_INFO(...) ((void)0)
struct sof_softc { uint32_t ipc4_reply_status; };
static unsigned calls, fail_at;
static const void *payloads[3];
static size_t sizes[3];
static uint32_t primaries[3], extensions[3];
static int
sof_ipc4_tx(struct sof_softc *sc, uint32_t primary, uint32_t extension,
    const void *data, size_t size, void *reply, size_t reply_size, size_t *rx)
{
    (void)sc; (void)reply; (void)reply_size;
    assert(calls < 3);
    primaries[calls] = primary;
    extensions[calls] = extension;
    payloads[calls] = data;
    sizes[calls] = size;
    calls++;
    *rx = 0;
    return calls == fail_at ? EIO : 0;
}
""" + source[start:end] + r"""
int main(void)
{
    struct sof_softc sc = {0};
    struct sof_ipc4_module module = {0};
    uint8_t first[8] = {0}, second[12] = {0};
    struct ipc4_module_init_instance init;
    struct ipc4_module_large_config config;
    const char *names[] = { "eqiir.2.1", "eqfir.2.1", "drc.2.1" };
    const unsigned blob_sizes[] = { 88, 56, 108 };
    uint8_t blob[108] = {0};
    unsigned index;

    module.kind = SOF_IPC4_PROCESS;
    module.module_id = 7;
    module.instance_id = 2;
    module.pipeline_id = 11;
    module.param_bytes = SOF_IPC4_BASE_CFG_SIZE;
    module.config_count = 2;
    module.configs[0].data = first;
    module.configs[0].size = sizeof(first);
    module.configs[1].data = second;
    module.configs[1].size = sizeof(second);
    module.configs[1].param_id = 3;
    assert(sof_ipc4_init_module(&sc, &module) == 0);
    assert(calls == 3 && module.initialized);
    init.primary.dat = primaries[0];
    init.extension.dat = extensions[0];
    assert(init.primary.r.type == SOF_IPC4_MOD_INIT_INSTANCE);
    assert(init.primary.r.module_id == 7 && init.primary.r.instance_id == 2);
    assert(init.extension.r.ppl_instance_id == 11);
    assert(init.extension.r.param_block_size == SOF_IPC4_BASE_CFG_SIZE / 4);
    assert(payloads[0] == module.param && sizes[0] == SOF_IPC4_BASE_CFG_SIZE);
    config.primary.dat = primaries[1];
    config.extension.dat = extensions[1];
    assert(config.primary.r.type == SOF_IPC4_MOD_LARGE_CONFIG_SET);
    assert(config.extension.r.init_block && config.extension.r.final_block);
    assert(config.extension.r.data_off_size == sizeof(first));
    assert(payloads[1] == first && sizes[1] == sizeof(first));
    config.extension.dat = extensions[2];
    assert(config.extension.r.large_param_id == 3);
    assert(payloads[2] == second && sizes[2] == sizeof(second));
    calls = 0; fail_at = 1; module.initialized = 0;
    assert(sof_ipc4_init_module(&sc, &module) == EIO);
    assert(calls == 1 && !module.initialized);
    calls = 0; fail_at = 2; module.initialized = 0;
    assert(sof_ipc4_init_module(&sc, &module) == EIO);
    assert(calls == 2 && module.initialized);
    calls = 0; fail_at = 0; module.initialized = 0;
    module.configs[0].size = SOF_IPC4_MAILBOX_SIZE + 1;
    assert(sof_ipc4_init_module(&sc, &module) == EINVAL);
    assert(calls == 1 && module.initialized);
    for (index = 0; index < 3; index++) {
        memset(&module, 0, sizeof(module));
        strcpy(module.name, names[index]);
        module.kind = SOF_IPC4_PROCESS;
        module.param_bytes = SOF_IPC4_BASE_CFG_SIZE;
        module.config_count = 1;
        module.configs[0].data = blob;
        module.configs[0].size = blob_sizes[index];
        calls = 0;
        assert(sof_ipc4_init_module(&sc, &module) == 0);
        init.extension.dat = extensions[0];
        config.extension.dat = extensions[1];
        assert(calls == 2 && init.extension.r.param_block_size == 10);
        assert(payloads[0] == module.param && sizes[0] == 40);
        assert(config.extension.r.large_param_id == 0);
        assert(config.extension.r.data_off_size == blob_sizes[index]);
        assert(payloads[1] == blob && sizes[1] == blob_sizes[index]);
    }
    memset(&module, 0, sizeof(module));
    module.kind = SOF_IPC4_PROCESS;
    module.in_pins = module.out_pins = 1;
    module.in_formats = module.out_formats = 1;
    module.param_bytes = SOF_IPC4_BASE_CFG_SIZE;
    module.in = (struct sof_ipc4_format){ .rate = 44100, .depth = 24,
        .ch_map = 0xabcdef01, .ch_cfg = 2, .interleaving = 1,
        .fmt_cfg = 0x21804, .buffer_size = 528 };
    module.out = (struct sof_ipc4_format){ .rate = 48000, .depth = 32,
        .ch_map = 0x12345678, .ch_cfg = 3, .interleaving = 0,
        .fmt_cfg = 0x12002, .buffer_size = 384 };
    assert(sof_ipc4_tdfb_prepare(&module) == 0);
    calls = 0;
    assert(sof_ipc4_init_module(&sc, &module) == 0);
    init.extension.dat = extensions[0];
    assert(init.extension.r.param_block_size == 30);
    assert(sizes[0] == 120 && payloads[0] == module.init_extra);
    assert(sof_ipc4_read_le32(module.init_extra + 40) == 0x10001);
    assert(sof_ipc4_read_le32(module.init_extra + 56) == module.in.pin_index);
    assert(sof_ipc4_read_le32(module.init_extra + 60) == 528);
    assert(sof_ipc4_read_le32(module.init_extra + 64) == 44100);
    assert(sof_ipc4_read_le32(module.init_extra + 68) == 24);
    assert(sof_ipc4_read_le32(module.init_extra + 72) == 0xabcdef01);
    assert(sof_ipc4_read_le32(module.init_extra + 76) == 2);
    assert(sof_ipc4_read_le32(module.init_extra + 80) == 1);
    assert(sof_ipc4_read_le32(module.init_extra + 84) == 0x21804);
    assert(sof_ipc4_read_le32(module.init_extra + 88) == module.out.pin_index);
    assert(sof_ipc4_read_le32(module.init_extra + 92) == 384);
    assert(sof_ipc4_read_le32(module.init_extra + 96) == 48000);
    assert(sof_ipc4_read_le32(module.init_extra + 100) == 32);
    assert(sof_ipc4_read_le32(module.init_extra + 104) == 0x12345678);
    assert(sof_ipc4_read_le32(module.init_extra + 108) == 3);
    assert(sof_ipc4_read_le32(module.init_extra + 112) == 0);
    assert(sof_ipc4_read_le32(module.init_extra + 116) == 0x12002);
    module.in.pin_index = 1;
    assert(sof_ipc4_tdfb_prepare(&module) == EINVAL);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "ipc4_module_init"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-I", str(root), "-I", str(root / "vendor"), "-x", "c",
                    "-", "-x", "none", str(root / "sof_ipc4.c"), "-o", str(binary)],
                   input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS IPC4 process initialization, config ordering, and failures")