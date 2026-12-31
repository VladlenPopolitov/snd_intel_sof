#!/usr/bin/env python3

import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parent.parent
source = (root / "sof_dsp.c").read_text()
start = source.index("static void\nsof_load_blob_task(")
end = source.index("\nstatic int\nsof_load_blob(", start)
harness = r"""
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define SOF_IPC_V3 3
#define SOF_IPC_V4 4
#define SOF_INFO(...) ((void)0)
#define device_printf(...) ((void)0)
struct sof_softc { int ipc_version; };
struct sof_fw_blob { int unused; };
struct sof_blob_load_task {
    struct sof_softc *sc;
    struct sof_fw_blob *blob;
    const char *name, *ext;
    char path[1024];
    int error;
};
static char paths[3][1024];
static int calls, success_at, failure_at;
static int sof_read_blob_file(const char *path, struct sof_fw_blob *blob)
{
    (void)blob;
    assert(calls < 3);
    strcpy(paths[calls++], path);
    if (calls == success_at) return 0;
    if (calls == failure_at) return EACCES;
    return ENOENT;
}
""" + source[start:end] + r"""
int main(void)
{
    struct sof_softc sc = { SOF_IPC_V3 };
    struct sof_fw_blob blob = {0};
    struct sof_blob_load_task task = { .sc = &sc, .blob = &blob,
        .name = "sof-tgl", .ext = ".ri" };
    sof_load_blob_task(&task, 0);
    assert(task.error == ENOENT && calls == 3);
    assert(strcmp(paths[0], "/boot/firmware/ipc3/sof-tgl.ri") == 0);
    assert(strcmp(paths[1], "/boot/firmware/sof-tgl.ri") == 0);
    assert(strcmp(paths[2], "/boot/firmware/intel/sof/sof-tgl.ri") == 0);
    calls = 0; success_at = 2;
    sof_load_blob_task(&task, 0);
    assert(task.error == 0 && calls == 2);
    calls = 0; success_at = 0; failure_at = 1;
    sof_load_blob_task(&task, 0);
    assert(task.error == EACCES && calls == 1);
    calls = 0; failure_at = 0; sc.ipc_version = SOF_IPC_V4;
    sof_load_blob_task(&task, 0);
    assert(task.error == ENOENT && calls == 2);
    assert(strcmp(paths[0], "/boot/firmware/ipc4/sof-tgl.ri") == 0);
    assert(strcmp(paths[1], "/boot/firmware/intel/sof-ipc4/sof-tgl.ri") == 0);
    calls = 0; task.ext = ".tplg";
    sof_load_blob_task(&task, 0);
    assert(task.error == ENOENT && calls == 2);
    assert(strcmp(paths[1], "/boot/firmware/intel/sof-ipc4-tplg/sof-tgl.tplg") == 0);
    calls = 0; sc.ipc_version = SOF_IPC_V3;
    sof_load_blob_task(&task, 0);
    assert(task.error == ENOENT && calls == 3);
    assert(strcmp(paths[2], "/boot/firmware/intel/sof-tplg/sof-tgl.tplg") == 0);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "test_ipc_firmware_paths"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-parameter", "-x", "c", "-", "-o", str(binary)],
                   input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS IPC3 and IPC4 firmware search precedence and failures")