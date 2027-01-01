#!/usr/bin/env python3

import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parent.parent
source = (root / "sof_pcm.c").read_text()
start = source.index("static void\nsof_pcm_ipc4_copy(")
end = source.index("\nstatic void\nsof_pcm_play_poll(", start)
harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MA_OWNED 1
#define BUS_DMASYNC_PREWRITE 1
#define mtx_assert(...) ((void)0)
struct snd_dbuf { uint32_t readyptr, ready; };
struct sof_softc { uint8_t *dma; void *play_dma_tag, *play_dma_map; };
struct sof_pcm_chan {
    struct sof_softc *sc;
    struct snd_dbuf *buffer;
    uint8_t *play_buffer;
    uint32_t base_pos, bufsize, play_clean_pos, play_hw_pos;
    bool running;
};
static void *sof_dsp_playback_buffer(struct sof_softc *sc) { return sc->dma; }
static uint32_t sndbuf_getreadyptr(struct snd_dbuf *buf) { return buf->readyptr; }
static uint32_t sndbuf_getready(struct snd_dbuf *buf) { return buf->ready; }
static void bus_dmamap_sync(void *tag, void *map, int flags)
{ (void)tag; (void)map; (void)flags; }
""" + source[start:end] + r"""
int main(void)
{
    uint8_t dma[16] = {0}, source[16];
    struct sof_softc sc = { .dma = dma };
    struct snd_dbuf buffer = { .readyptr = 4, .ready = 8 };
    struct sof_pcm_chan ch = { .sc = &sc, .buffer = &buffer,
        .play_buffer = source, .base_pos = 10, .bufsize = 16,
        .play_hw_pos = 4, .running = true };
    unsigned index;
    for (index = 0; index < 16; index++)
        source[index] = index + 1;
    memset(dma, 0xff, sizeof(dma));
    sof_pcm_ipc4_refill(&ch);
    for (index = 0; index < 4; index++)
        assert(dma[(10 + index) % 16] == 0);
    for (index = 4; index < 12; index++)
        assert(dma[(10 + index) % 16] == source[index]);
    ch.play_hw_pos = 14;
    buffer.readyptr = 14;
    buffer.ready = 4;
    sof_pcm_ipc4_refill(&ch);
    for (index = 4; index < 14; index++)
        assert(dma[(10 + index) % 16] == 0);
    for (index = 0; index < 4; index++)
        assert(dma[(10 + 14 + index) % 16] == source[(14 + index) % 16]);
    ch.running = false;
    memset(dma, 0xaa, sizeof(dma));
    sof_pcm_ipc4_refill(&ch);
    for (index = 0; index < 16; index++)
        assert(dma[index] == 0xaa);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    binary = pathlib.Path(directory) / "ipc4_ring"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-x", "c",
                    "-", "-o", str(binary)], input=harness, text=True, check=True)
    subprocess.run([str(binary)], check=True)
print("PASS IPC4 PCM ring refill, clearing and wraparound")