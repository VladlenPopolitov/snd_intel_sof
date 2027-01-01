#!/usr/bin/env python3

import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parent.parent
source = (root / "sof_pcm.c").read_text()
start = source.index("static bool\nsof_pcm_want_hda(")
end = source.index("\nstatic void\nsof_pcm_ipc4_copy(", start)
harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define SOF_DMA_AUDIO_SIZE 32U
#define SOF_DEFAULT_SAMPLE_RATE 48000U
#define SOF_IPC_V3 3
#define SOF_IPC_V4 4
#define SOF_HDA_SD1_BASE 0xa0
#define SOF_HDA_SD_LPIB 4
#define BUS_DMASYNC_POSTREAD 1
#define MA_OWNED 1
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define SOF_DBG(...) ((void)0)
#define mtx_assert(...) ((void)0)
#define atomic_load_acq_int(value) (*(value))
struct sof_softc {
    bool hda_cap_ready, capture_muted;
    uint8_t *rec_hda_buf, *dma_kva;
    uint32_t dma_audio_off, hda_pos, dmic_pos, dmic_fifo_bits;
    int ipc_version;
    void *dma_tag, *dma_map;
    struct { unsigned headset_mic_plugged; } codec;
    void *hda_cap_dma_tag, *hda_cap_dma_map;
};
struct sof_pcm_chan {
    struct sof_softc *sc;
    uint32_t sample_rate, channels, frame_bytes, rec_source_pos, rec_write_pos;
    uint8_t *rec_buffer;
    bool running, rec_use_hda;
};
static uint32_t sof_hda_read4(struct sof_softc *sc, unsigned offset)
{ (void)offset; return sc->hda_pos; }
static uint32_t sof_dsp_capture_rawpos(struct sof_softc *sc)
{ return sc->dmic_pos; }
static void bus_dmamap_sync(void *tag, void *map, int flags)
{ (void)tag; (void)map; (void)flags; }
""" + source[start:end] + r"""
int main(void)
{
    uint8_t dmic[32], hda[32], output[32] = {0};
    struct sof_softc sc = { .hda_cap_ready = true, .dma_kva = dmic,
        .rec_hda_buf = hda };
    struct sof_pcm_chan ch = { .sc = &sc, .sample_rate = 48000,
        .channels = 2, .frame_bytes = 8, .rec_buffer = output, .running = true };
    unsigned index;
    for (index = 0; index < 32; index++) {
        dmic[index] = index + 1;
        hda[index] = index + 101;
    }
    sc.dmic_pos = 16;
    sof_pcm_capture_update(&ch);
    assert(ch.rec_write_pos == 16 && memcmp(output, dmic, 16) == 0);
    sc.codec.headset_mic_plugged = 1;
    sc.hda_pos = 24;
    sof_pcm_capture_update(&ch);
    assert(ch.rec_use_hda && ch.rec_source_pos == 24 && ch.rec_write_pos == 16);
    sc.hda_pos = 8;
    sof_pcm_capture_update(&ch);
    assert(ch.rec_write_pos == 0 && memcmp(output + 16, hda + 24, 8) == 0);
    assert(memcmp(output + 24, hda, 8) == 0);
    sc.codec.headset_mic_plugged = 0;
    sc.dmic_pos = 24;
    sof_pcm_capture_update(&ch);
    assert(!ch.rec_use_hda && ch.rec_write_pos == 0 && ch.rec_source_pos == 24);
    sc.dmic_pos = 8;
    sof_pcm_capture_update(&ch);
    assert(ch.rec_write_pos == 16 && memcmp(output, dmic + 24, 8) == 0);
    assert(memcmp(output + 8, dmic, 8) == 0);
    sc.capture_muted = true;
    sc.dmic_pos = 16;
    sof_pcm_capture_update(&ch);
    for (index = 16; index < 24; index++) assert(output[index] == 0);
    sc.capture_muted = false;
    sc.codec.headset_mic_plugged = 1;
    ch.channels = 4;
    assert(!sof_pcm_want_hda(&ch));
    ch.channels = 2;
    sc.hda_cap_ready = false;
    assert(!sof_pcm_want_hda(&ch));
    {
        int32_t samples[] = { 0, 1000000, -1000000, INT32_MAX,
            INT32_MIN, 1, -1, 0 };
        int32_t result[8];
        memcpy(dmic, samples, sizeof(samples));
        memset(output, 0, sizeof(output));
        sc.ipc_version = SOF_IPC_V3;
        sc.dmic_fifo_bits = 32;
        sc.dmic_pos = 16;
        ch.rec_use_hda = false;
        ch.rec_source_pos = 0;
        ch.rec_write_pos = 0;
        sof_pcm_capture_update(&ch);
        memcpy(result, output, 16);
        assert(result[0] == 0 && result[1] == 1000000);
        assert(result[2] == -1000000 && result[3] == INT32_MAX);
        ch.rec_source_pos = 16;
        ch.rec_write_pos = 24;
        sc.dmic_pos = 8;
        sof_pcm_capture_update(&ch);
        memcpy(result, output, sizeof(result));
        assert(result[6] == INT32_MIN && result[7] == 1);
        assert(result[0] == -1 && result[1] == 0 && result[2] == 0);
        sc.ipc_version = SOF_IPC_V4;
        ch.rec_source_pos = 0;
        ch.rec_write_pos = 0;
        sc.dmic_pos = 8;
        sof_pcm_capture_update(&ch);
        memcpy(result, output, 8);
        assert(result[0] == 0 && result[1] == 1000000);
    }
    return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "capture_switch"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS PCM capture source switching, rebasing and wraparound")