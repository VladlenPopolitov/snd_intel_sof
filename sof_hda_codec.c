/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Vladlen Popolitov
 */

#include "sof.h"

#define HDA_CORBLBASE	0x40
#define HDA_CORBUBASE	0x44
#define HDA_CORBWP	0x48
#define HDA_CORBRP	0x4a
#define HDA_CORBCTL	0x4c
#define HDA_CORBSTS	0x4d
#define HDA_CORBSIZE	0x4e
#define HDA_RIRBLBASE	0x50
#define HDA_RIRBUBASE	0x54
#define HDA_RIRBWP	0x58
#define HDA_RINTCNT	0x5a
#define HDA_RIRBCTL	0x5c
#define HDA_RIRBSTS	0x5d
#define HDA_RIRBSIZE	0x5e
#define HDA_RING_RUN	0x02
#define HDA_RING_RESET	0x8000
#define HDA_RIRB_UNSOL	0x10
#define HDA_RIRB_OVERRUN 0x04
#define HDA_RING_TIMEOUT_US 100000
#define HDA_RING_POLL_US 10
#define HDA_GET_PARAMETER 0xf00
#define HDA_GET_SUBSYSTEM 0xf20
#define HDA_GET_CONFIG_DEFAULT 0xf1c
#define HDA_GET_CONNECTION_LIST 0xf02
#define HDA_PARAM_NODE_COUNT 0x04
#define HDA_PARAM_FUNCTION_TYPE 0x05
#define HDA_PARAM_WIDGET_CAPS 0x09
#define HDA_PARAM_PCM_CAPS 0x0a
#define HDA_PARAM_STREAM_FORMATS 0x0b
#define HDA_PARAM_PIN_CAPS 0x0c
#define HDA_PARAM_INPUT_AMP_CAPS 0x0d
#define HDA_PARAM_CONNECTION_LENGTH 0x0e
#define HDA_PARAM_OUTPUT_AMP_CAPS 0x12
#define HDA_PCM_48K_24BIT_STEREO 0x0031
#define HDA_PCM_48K_16BIT_STEREO 0x0011

static int sof_hda_codec_walk(struct sof_softc *sc, uint8_t addr, uint32_t subsystem);
static int sof_hda_codec_route(struct sof_softc *sc, uint8_t addr,
	uint8_t group, uint8_t speaker, unsigned int node_start,
	unsigned int node_end, bool headphone);
static int sof_hda_codec_configure(struct sof_softc *sc, uint8_t addr,
	uint8_t group, uint8_t speaker, uint8_t dac, const uint8_t *parent,
	const uint8_t *selected, bool headphone);
static int sof_hda_codec_update_jack(struct sof_softc *sc);
static int sof_hda_codec_configure_mic(struct sof_softc *sc, uint8_t addr,
	uint8_t group, unsigned int mic_index);
static void sof_hda_jack_task(void *arg, int pending);
static int sof_codec_set8(struct sof_softc *sc, uint8_t addr, uint8_t nid,
	uint16_t set_verb, uint16_t get_verb, uint8_t value, uint8_t mask);

struct sof_rirb_entry {
	uint32_t response;
	uint32_t extended;
};

static void
sof_codec_dma_cb(void *arg, bus_dma_segment_t *segs, int nseg, int error)
{
	bus_addr_t *addr = arg;

	if (error == 0 && nseg == 1)
		*addr = segs[0].ds_addr;
}

static int
sof_codec_ring_size(struct sof_softc *sc, bus_size_t reg, uint16_t *size)
{
	uint8_t caps, code;

	caps = bus_read_1(sc->hda_res, reg);
	if (caps & 0x40) {
		code = 2;
		*size = 256;
	} else if (caps & 0x20) {
		code = 1;
		*size = 16;
	} else if (caps & 0x10) {
		code = 0;
		*size = 2;
	} else
		return (ENXIO);
	bus_write_1(sc->hda_res, reg, (caps & ~0x03) | code);
	return ((bus_read_1(sc->hda_res, reg) & 0x03) == code ? 0 : EIO);
}

static int
sof_codec_stop(struct sof_softc *sc)
{
	int elapsed;

	bus_write_1(sc->hda_res, HDA_CORBCTL, 0);
	bus_write_1(sc->hda_res, HDA_RIRBCTL, 0);
	for (elapsed = 0; elapsed < HDA_RING_TIMEOUT_US;
	    elapsed += HDA_RING_POLL_US) {
		if (((bus_read_1(sc->hda_res, HDA_CORBCTL) |
		    bus_read_1(sc->hda_res, HDA_RIRBCTL)) & HDA_RING_RUN) == 0)
			return (0);
		DELAY(HDA_RING_POLL_US);
	}
	return (ETIMEDOUT);
}

void
sof_hda_codec_fini(struct sof_softc *sc)
{
	struct sof_hda_codec *codec = &sc->codec;

	if (codec->initialized) {
		mtx_lock(&sc->mtx);
		codec->hp_available = false;
		sof_hda_write4(sc, SOF_HDA_INTCTL,
		    sof_hda_read4(sc, SOF_HDA_INTCTL) & ~SOF_HDA_INTCTL_CIE);
		bus_write_1(sc->hda_res, HDA_RIRBCTL, HDA_RING_RUN);
		mtx_unlock(&sc->mtx);
		taskqueue_drain(taskqueue_thread, &codec->jack_task);
		mtx_lock(&codec->mtx);
		codec->failed = true;
		if (sof_codec_stop(sc) != 0) {
			device_printf(sc->dev, "HDA codec DMA failed to stop\n");
			mtx_unlock(&codec->mtx);
			return;
		}
		codec->initialized = false;
		mtx_unlock(&codec->mtx);
		mtx_destroy(&codec->mtx);
		mtx_destroy(&codec->route_mtx);
	}
	if (codec->corb_loaded)
		bus_dmamap_unload(codec->dma_tag, codec->corb_map);
	if (codec->rirb_loaded)
		bus_dmamap_unload(codec->dma_tag, codec->rirb_map);
	if (codec->corb_kva != NULL)
		bus_dmamem_free(codec->dma_tag, codec->corb_kva, codec->corb_map);
	if (codec->rirb_kva != NULL)
		bus_dmamem_free(codec->dma_tag, codec->rirb_kva, codec->rirb_map);
	if (codec->dma_tag != NULL)
		bus_dma_tag_destroy(codec->dma_tag);
	memset(codec, 0, sizeof(*codec));
}

int
sof_hda_codec_init(struct sof_softc *sc)
{
	struct sof_hda_codec *codec = &sc->codec;
	int err;

	if ((bus_read_1(sc->hda_res, HDA_CORBCTL) & HDA_RING_RUN) != 0 ||
	    (bus_read_1(sc->hda_res, HDA_RIRBCTL) & HDA_RING_RUN) != 0)
		return (EBUSY);
	bus_write_1(sc->hda_res, HDA_CORBCTL, 0);
	bus_write_1(sc->hda_res, HDA_RIRBCTL, 0);
	err = bus_dma_tag_create(bus_get_dma_tag(sc->dev), PAGE_SIZE, 0,
	    BUS_SPACE_MAXADDR, BUS_SPACE_MAXADDR, NULL, NULL, PAGE_SIZE, 1,
	    PAGE_SIZE, 0, NULL, NULL, &codec->dma_tag);
	if (err != 0)
		return (err);
	err = bus_dmamem_alloc(codec->dma_tag, &codec->corb_kva,
	    BUS_DMA_WAITOK | BUS_DMA_ZERO | BUS_DMA_COHERENT, &codec->corb_map);
	if (err != 0)
		goto fail;
	err = bus_dmamap_load(codec->dma_tag, codec->corb_map, codec->corb_kva,
	    PAGE_SIZE, sof_codec_dma_cb, &codec->corb_paddr, BUS_DMA_NOWAIT);
	if (err != 0)
		goto fail;
	codec->corb_loaded = true;
	err = bus_dmamem_alloc(codec->dma_tag, &codec->rirb_kva,
	    BUS_DMA_WAITOK | BUS_DMA_ZERO | BUS_DMA_COHERENT, &codec->rirb_map);
	if (err != 0)
		goto fail;
	err = bus_dmamap_load(codec->dma_tag, codec->rirb_map, codec->rirb_kva,
	    PAGE_SIZE, sof_codec_dma_cb, &codec->rirb_paddr, BUS_DMA_NOWAIT);
	if (err != 0)
		goto fail;
	codec->rirb_loaded = true;
	if (codec->corb_paddr == 0 || codec->rirb_paddr == 0) {
		err = ENOMEM;
		goto fail;
	}
	err = sof_codec_ring_size(sc, HDA_CORBSIZE, &codec->corb_size);
	if (err != 0)
		goto fail;
	err = sof_codec_ring_size(sc, HDA_RIRBSIZE, &codec->rirb_size);
	if (err != 0)
		goto fail;
	sof_hda_write4(sc, HDA_CORBLBASE, (uint32_t)codec->corb_paddr);
	sof_hda_write4(sc, HDA_CORBUBASE, (uint32_t)(codec->corb_paddr >> 32));
	sof_hda_write4(sc, HDA_RIRBLBASE, (uint32_t)codec->rirb_paddr);
	sof_hda_write4(sc, HDA_RIRBUBASE, (uint32_t)(codec->rirb_paddr >> 32));
	bus_write_2(sc->hda_res, HDA_CORBWP, 0);
	bus_write_2(sc->hda_res, HDA_CORBRP, HDA_RING_RESET);
	bus_write_2(sc->hda_res, HDA_CORBRP, 0);
	bus_write_2(sc->hda_res, HDA_RIRBWP, HDA_RING_RESET);
	bus_write_2(sc->hda_res, HDA_RINTCNT, 1);
	bus_write_1(sc->hda_res, HDA_CORBSTS, 0x01);
	bus_write_1(sc->hda_res, HDA_RIRBSTS, 0x05);
	bus_dmamap_sync(codec->dma_tag, codec->rirb_map, BUS_DMASYNC_PREREAD);
	mtx_init(&codec->mtx, "sof codec", NULL, MTX_DEF);
	mtx_init(&codec->route_mtx, "sof codec route", NULL, MTX_DEF);
	codec->headset_mic_mode = sc->saved_headset_mic_mode;
	TASK_INIT(&codec->jack_task, 0, sof_hda_jack_task, sc);
	codec->initialized = true;
	bus_write_1(sc->hda_res, HDA_RIRBCTL, HDA_RING_RUN);
	bus_write_1(sc->hda_res, HDA_CORBCTL, HDA_RING_RUN);
	if ((bus_read_1(sc->hda_res, HDA_RIRBCTL) & HDA_RING_RUN) == 0 ||
	    (bus_read_1(sc->hda_res, HDA_CORBCTL) & HDA_RING_RUN) == 0) {
		err = EIO;
		goto fail;
	}
	SOF_TRACE(sc, "HDA codec rings: CORB=%#jx (%u) RIRB=%#jx (%u)\n",
	    (uintmax_t)codec->corb_paddr, codec->corb_size,
	    (uintmax_t)codec->rirb_paddr, codec->rirb_size);
	return (0);
fail:
	sof_hda_codec_fini(sc);
	return (err);
}

int
sof_hda_codec_verb(struct sof_softc *sc, uint8_t codec_addr, uint8_t nid,
    uint16_t verb, uint8_t payload, uint32_t *response)
{
	struct sof_hda_codec *codec = &sc->codec;
	struct sof_rirb_entry *entries = codec->rirb_kva;
	uint32_t *corb = codec->corb_kva;
	uint32_t extended, value;
	uint16_t wp;
	int elapsed, err;

	if (!codec->initialized || response == NULL || codec_addr > 15 ||
	    verb > 0xfff)
		return (EINVAL);
	mtx_lock(&codec->mtx);
	if (codec->failed) {
		mtx_unlock(&codec->mtx);
		return (EIO);
	}
	codec->corb_wp = (codec->corb_wp + 1) % codec->corb_size;
	corb[codec->corb_wp] = htole32(((uint32_t)codec_addr << 28) |
	    ((uint32_t)nid << 20) | ((uint32_t)verb << 8) | payload);
	bus_dmamap_sync(codec->dma_tag, codec->corb_map, BUS_DMASYNC_PREWRITE);
	bus_write_2(sc->hda_res, HDA_CORBWP, codec->corb_wp);
	err = ETIMEDOUT;
	for (elapsed = 0; elapsed < HDA_RING_TIMEOUT_US;
	    elapsed += HDA_RING_POLL_US) {
		if ((bus_read_1(sc->hda_res, HDA_RIRBSTS) & HDA_RIRB_OVERRUN) ||
		    atomic_load_acq_int(&codec->rirb_overrun) != 0) {
			err = EIO;
			break;
		}
		wp = bus_read_2(sc->hda_res, HDA_RIRBWP) & 0xff;
		if (wp >= codec->rirb_size) {
			err = EIO;
			break;
		}
		if (wp == codec->rirb_rp) {
			DELAY(HDA_RING_POLL_US);
			continue;
		}
		bus_dmamap_sync(codec->dma_tag, codec->rirb_map,
		    BUS_DMASYNC_POSTREAD);
		while (codec->rirb_rp != wp) {
			codec->rirb_rp = (codec->rirb_rp + 1) % codec->rirb_size;
			value = le32toh(entries[codec->rirb_rp].response);
			extended = le32toh(entries[codec->rirb_rp].extended);
			if ((extended & HDA_RIRB_UNSOL) != 0) {
				codec->jack_pending = true;
				continue;
			}
			if ((extended & HDA_RIRB_UNSOL) == 0 &&
			    (extended & 0x0f) == codec_addr) {
				*response = value;
				err = 0;
				break;
			}
		}
		bus_dmamap_sync(codec->dma_tag, codec->rirb_map,
		    BUS_DMASYNC_PREREAD);
		if (err == 0)
			break;
	}
	if (err != 0) {
		if (err == ETIMEDOUT) {
			uint16_t wp;

			wp = bus_read_2(sc->hda_res, HDA_RIRBWP) & 0xff;
			if (wp < codec->rirb_size)
				codec->rirb_rp = wp;
			SOF_DBG(sc,
			    "HDA codec %u verb 0x%03x timed out; RIRB=wp=%u rp=%u CORBWP=%u CORBRP=%u\n",
			    codec_addr, verb, wp,
			    codec->rirb_rp,
			    bus_read_2(sc->hda_res, HDA_CORBWP),
			    bus_read_2(sc->hda_res, HDA_CORBRP) & 0xff);
		} else {
			codec->failed = true;
			device_printf(sc->dev,
			    "HDA codec %u verb 0x%03x failed: %d CORBWP=%u CORBRP=%u RIRBWP=%u\n",
			    codec_addr, verb, err,
			    bus_read_2(sc->hda_res, HDA_CORBWP),
			    bus_read_2(sc->hda_res, HDA_CORBRP) & 0xff,
			    bus_read_2(sc->hda_res, HDA_RIRBWP) & 0xff);
		}
	}
	mtx_unlock(&codec->mtx);
	return (err);
}

int
sof_hda_codec_probe(struct sof_softc *sc)
{
	uint32_t id, subsystem, nodes;
	uint16_t states;
	int addr, count, err;

	states = bus_read_2(sc->hda_res, SOF_HDA_STATESTS);
	SOF_INFO(sc, "HDA codec: STATESTS=0x%04x\n", states);
	count = 0;
	for (addr = 0; addr < 15; addr++) {
		if ((states & (1U << addr)) == 0)
			continue;
		err = sof_hda_codec_verb(sc, addr, 0, HDA_GET_PARAMETER, 0, &id);
		if (err == 0 && id == 0)
			err = sof_hda_codec_verb(sc, addr, 1, HDA_GET_PARAMETER, 0, &id);
		if (err != 0) {
			SOF_DBG(sc,
			    "HDA codec %d: GET_PARAMETER vendor failed: %d (continuing)\n",
			    addr, err);
			continue;
		}
		count++;
		subsystem = 0;
		nodes = 0;
		err = sof_hda_codec_verb(sc, addr, 1, HDA_GET_SUBSYSTEM, 0,
		    &subsystem);
		if (err == 0)
			err = sof_hda_codec_verb(sc, addr, 1, HDA_GET_PARAMETER, 4,
			    &nodes);
		SOF_INFO(sc, "HDA codec %d: vendor=0x%04x device=0x%04x subsys=0x%08x node_count=%u start_nid=%u\n",
		    addr, id >> 16, id & 0xffff, subsystem, nodes & 0xff,
		    (nodes >> 16) & 0xff);
		if (err != 0)
			SOF_DBG(sc,
			    "HDA codec %d: identification incomplete: %d (continuing)\n",
			    addr, err);
		else if ((err = sof_hda_codec_walk(sc, addr, subsystem)) != 0)
			SOF_DBG(sc,
			    "HDA codec %d: widget walk failed: %d (continuing)\n",
			    addr, err);
	}
	SOF_INFO(sc, "HDA codec probe: %d codec(s) found\n", count);
	return (count);
}

static int
sof_codec_connection_index(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint8_t target, unsigned int *found)
{
	uint32_t caps, length, entries;
	unsigned int index, stride, item, entry, child, previous, first, expanded;
	int err;

	err = sof_hda_codec_verb(sc, addr, nid, HDA_GET_PARAMETER,
	    HDA_PARAM_WIDGET_CAPS, &caps);
	if (err != 0)
		return (err);
	if ((caps & 0x100) == 0)
		return (ENOENT);
	err = sof_hda_codec_verb(sc, addr, nid, HDA_GET_PARAMETER,
	    HDA_PARAM_CONNECTION_LENGTH, &length);
	if (err != 0)
		return (err);
	stride = (length & 0x80) ? 2 : 4;
	previous = expanded = 0;
	for (index = 0; index < (length & 0x7f); index += stride) {
		err = sof_hda_codec_verb(sc, addr, nid, HDA_GET_CONNECTION_LIST,
		    index, &entries);
		if (err != 0)
			return (err);
		for (item = 0; item < stride && index + item < (length & 0x7f); item++) {
			entry = (entries >> (item * (32 / stride))) &
			    (stride == 2 ? 0xffff : 0xff);
			child = entry & (stride == 2 ? 0x7fff : 0x7f);
			if (child == 0 || child > 255)
				return (EINVAL);
			first = child;
			if (entry & (stride == 2 ? 0x8000 : 0x80)) {
				if (previous == 0 || previous >= child)
					return (EINVAL);
				first = previous + 1;
			}
			for (; first <= child; first++, expanded++) {
				if (expanded > 255)
					return (EINVAL);
				if (first == target) {
					*found = expanded;
					return (0);
				}
			}
			previous = child;
		}
	}
	return (ENOENT);
}

static int
sof_hda_codec_walk(struct sof_softc *sc, uint8_t addr, uint32_t subsystem)
{
	uint32_t root, type, nodes, caps, pin_caps, config, length, entries, value, codec_id;
	unsigned int group, group_end, nid, node_start, node_end, index, stride;
	unsigned int adc_index, mic_index;
	int speaker, headphone;
	int err;

	err = sof_hda_codec_verb(sc, addr, 0, HDA_GET_PARAMETER,
	    HDA_PARAM_NODE_COUNT, &root);
	if (err != 0)
		return (err);
	group = (root >> 16) & 0xff;
	group_end = group + (root & 0xff);
	if (group_end > 256)
		return (EINVAL);
	for (; group < group_end; group++) {
		err = sof_hda_codec_verb(sc, addr, group, HDA_GET_PARAMETER,
		    HDA_PARAM_FUNCTION_TYPE, &type);
		if (err != 0)
			return (err);
		if ((type & 0xff) != 1)
			continue;
		err = sof_hda_codec_verb(sc, addr, group, HDA_GET_PARAMETER,
		    HDA_PARAM_NODE_COUNT, &nodes);
		if (err != 0)
			return (err);
		nid = (nodes >> 16) & 0xff;
		node_start = nid;
		node_end = nid + (nodes & 0xff);
		if (node_end > 256)
			return (EINVAL);
		speaker = -1;
		headphone = -1;
		SOF_TRACE(sc, "HDA codec %u: AFG=0x%02x widgets=0x%02x..0x%02x\n",
		    addr, group, nid, node_end ? node_end - 1 : 0);
		for (; nid < node_end; nid++) {
			err = sof_hda_codec_verb(sc, addr, nid, HDA_GET_PARAMETER,
			    HDA_PARAM_WIDGET_CAPS, &caps);
			if (err != 0)
				return (err);
			SOF_TRACE(sc, "HDA codec %u widget 0x%02x: type=%u caps=0x%08x\n",
			    addr, nid, (caps >> 20) & 0x0f, caps);
			if (((caps >> 20) & 0x0f) == 0) {
				err = sof_hda_codec_verb(sc, addr,
				    (caps & 0x10) ? nid : group, HDA_GET_PARAMETER,
				    HDA_PARAM_PCM_CAPS, &value);
				if (err != 0)
					return (err);
				SOF_TRACE(sc, "HDA codec %u DAC 0x%02x: PCM caps=0x%08x\n",
				    addr, nid, value);
			}
			if ((caps & 0x06) != 0) {
				if (caps & 0x02) {
					err = sof_hda_codec_verb(sc, addr,
					    (caps & 0x08) ? nid : group,
					    HDA_GET_PARAMETER, HDA_PARAM_INPUT_AMP_CAPS, &value);
					if (err != 0)
						return (err);
					SOF_TRACE(sc, "HDA codec %u widget 0x%02x input amp caps=0x%08x\n",
					    addr, nid, value);
				}
				if (caps & 0x04) {
					err = sof_hda_codec_verb(sc, addr,
					    (caps & 0x08) ? nid : group,
					    HDA_GET_PARAMETER, HDA_PARAM_OUTPUT_AMP_CAPS, &value);
					if (err != 0)
						return (err);
					SOF_TRACE(sc, "HDA codec %u widget 0x%02x output amp caps=0x%08x\n",
					    addr, nid, value);
				}
			}
			if (((caps >> 20) & 0x0f) == 4) {
				err = sof_hda_codec_verb(sc, addr, nid,
				    HDA_GET_PARAMETER, HDA_PARAM_PIN_CAPS, &pin_caps);
				if (err != 0)
					return (err);
				err = sof_hda_codec_verb(sc, addr, nid,
				    HDA_GET_CONFIG_DEFAULT, 0, &config);
				if (err != 0)
					return (err);
				SOF_TRACE(sc, "HDA codec %u pin 0x%02x: caps=0x%08x config=0x%08x device=%u connectivity=%u\n",
				    addr, nid, pin_caps, config,
				    (config >> 20) & 0x0f, config >> 30);
				if ((pin_caps & 0x10) != 0 && (config >> 30) != 1) {
					if (((config >> 20) & 0x0f) == 1 &&
					    (config >> 30) >= 2 && speaker < 0)
						speaker = nid;
					if (((config >> 20) & 0x0f) == 2 && headphone < 0)
						headphone = nid;
				}
			}
			if ((caps & 0x100) == 0)
				continue;
			err = sof_hda_codec_verb(sc, addr, nid, HDA_GET_PARAMETER,
			    HDA_PARAM_CONNECTION_LENGTH, &length);
			if (err != 0)
				return (err);
			stride = (length & 0x80) ? 2 : 4;
			for (index = 0; index < (length & 0x7f); index += stride) {
				err = sof_hda_codec_verb(sc, addr, nid,
				    HDA_GET_CONNECTION_LIST, index, &entries);
				if (err != 0)
					return (err);
				SOF_TRACE(sc, "HDA codec %u widget 0x%02x connections[%u]: length=0x%02x entries=0x%08x\n",
				    addr, nid, index, length & 0xff, entries);
			}
		}
		if (speaker < 0) {
			device_printf(sc->dev, "HDA codec %u: no fixed speaker pin found\n", addr);
			continue;
		}
		err = sof_hda_codec_route(sc, addr, group, speaker, node_start,
		    node_end, false);
		if (err != 0)
			device_printf(sc->dev,
			    "HDA codec %u: speaker route unavailable: %d\n", addr, err);
		else if (headphone >= 0 && !sc->codec.hp_available) {
			err = sof_hda_codec_route(sc, addr, group, headphone,
			    node_start, node_end, true);
			if (err != 0)
				device_printf(sc->dev,
				    "HDA codec %u: headphone route unavailable: %d\n",
				    addr, err);
		}
		if (sc->codec.hp_available && sc->codec.hp_codec == addr &&
		    sof_hda_codec_verb(sc, addr, 0, HDA_GET_PARAMETER, 0,
		    &codec_id) == 0 &&
		    (codec_id == 0x10ec0255 || codec_id == 0x10ec0287) &&
		    sof_codec_connection_index(sc, addr, 0x08, 0x23, &adc_index) == 0 &&
		    adc_index == 0 &&
		    sof_codec_connection_index(sc, addr, 0x23, 0x19, &mic_index) == 0) {
			unsigned int mic_left, mic_right;

			mtx_lock(&sc->codec.route_mtx);
			sc->codec.mic_codec_id = codec_id;
			sc->codec.mic_subsys_id = subsystem;
			sc->codec.mic_codec = addr;
			err = sof_codec_quirk_run(sc, sc->suspended ?
			    SOF_CODEC_QUIRK_RESUME : SOF_CODEC_QUIRK_PROBE, false);
			if (err == 0)
				err = sof_hda_codec_configure_mic(sc, addr, group, mic_index);
			mtx_unlock(&sc->codec.route_mtx);
			if (err != 0)
				device_printf(sc->dev, "HDA codec %u: headset mic route unavailable: %d\n",
				    addr, err);
			else {
				mtx_lock(&sc->mtx);
				mic_left = sc->saved_mic_left;
				mic_right = sc->saved_mic_right;
				mtx_unlock(&sc->mtx);
				sof_hda_codec_set_mic_gain(sc, mic_left, mic_right);
				mtx_lock(&sc->codec.route_mtx);
				err = sof_hda_codec_update_jack(sc);
				mtx_unlock(&sc->codec.route_mtx);
				if (err != 0)
					device_printf(sc->dev, "HDA codec %u: headset mic detection failed: %d\n",
					    addr, err);
			}
		}
	}
	return (0);
}

static int
sof_hda_codec_route(struct sof_softc *sc, uint8_t addr, uint8_t group,
	uint8_t speaker, unsigned int node_start, unsigned int node_end,
	bool headphone)
{
	uint8_t queue[256], parent[256], selected[256];
	bool seen[256];
	uint32_t caps, length, entries, pcm, formats, pin_caps, response;
	unsigned int head, tail, nid, index, stride, item, entry, previous;
	unsigned int child, first, expanded, dac, format_node, left, right;
	int err;

	memset(seen, 0, sizeof(seen));
	memset(parent, 0, sizeof(parent));
	memset(selected, 0, sizeof(selected));
	head = 0;
	tail = 0;
	queue[tail++] = speaker;
	seen[speaker] = true;
	dac = 256;
	while (head < tail) {
		nid = queue[head++];
		err = sof_hda_codec_verb(sc, addr, nid, HDA_GET_PARAMETER,
		    HDA_PARAM_WIDGET_CAPS, &caps);
		if (err != 0)
			return (err);
		if (((caps >> 20) & 0x0f) == 0 && (caps & 0x200) == 0) {
			dac = nid;
			break;
		}
		if ((caps & 0x100) == 0 ||
		    (((caps >> 20) & 0x0f) != 2 &&
		    ((caps >> 20) & 0x0f) != 3 &&
		    ((caps >> 20) & 0x0f) != 4))
			continue;
		err = sof_hda_codec_verb(sc, addr, nid, HDA_GET_PARAMETER,
		    HDA_PARAM_CONNECTION_LENGTH, &length);
		if (err != 0)
			return (err);
		stride = (length & 0x80) ? 2 : 4;
		previous = 0;
		expanded = 0;
		for (index = 0; index < (length & 0x7f); index += stride) {
			err = sof_hda_codec_verb(sc, addr, nid,
			    HDA_GET_CONNECTION_LIST, index, &entries);
			if (err != 0)
				return (err);
			for (item = 0; item < stride && index + item < (length & 0x7f); item++) {
				entry = (entries >> (item * (32 / stride))) &
				    ((stride == 2) ? 0xffff : 0xff);
				child = entry & ((stride == 2) ? 0x7fff : 0x7f);
				if (child == 0 || child > 255)
					return (EINVAL);
				first = child;
				if ((entry & ((stride == 2) ? 0x8000 : 0x80)) != 0) {
					if (previous == 0 || previous >= child)
						return (EINVAL);
					first = previous + 1;
				}
				for (; first <= child; first++, expanded++) {
					if (expanded > 255)
						return (EINVAL);
					if (first < node_start || first >= node_end)
						continue;
					if (seen[first])
						continue;
					seen[first] = true;
					parent[first] = nid;
					selected[first] = expanded;
					queue[tail++] = first;
				}
				previous = child;
			}
		}
	}
	if (dac == 256)
		return (ENOENT);
	err = sof_hda_codec_verb(sc, addr, dac, HDA_GET_PARAMETER,
	    HDA_PARAM_WIDGET_CAPS, &caps);
	if (err != 0)
		return (err);
	format_node = (caps & 0x10) ? dac : group;
	err = sof_hda_codec_verb(sc, addr, format_node, HDA_GET_PARAMETER,
	    HDA_PARAM_PCM_CAPS, &pcm);
	if (err != 0)
		return (err);
	SOF_INFO(sc, "HDA codec %u: %s pin=0x%02x DAC=0x%02x PCM caps=0x%08x\n",
	    addr, headphone ? "headphone" : "speaker", speaker, dac, pcm);
	for (nid = dac; nid != speaker; nid = parent[nid])
		SOF_TRACE(sc, "HDA codec %u route: 0x%02x -> 0x%02x input=%u\n",
		    addr, nid, parent[nid], selected[nid]);
	if ((caps & 1) == 0 || (pcm & 0x00080040) != 0x00080040) {
		device_printf(sc->dev,
		    "HDA codec %u: DAC 0x%02x does not support requested 48 kHz stereo 24-bit PCM; no route settings applied\n",
		    addr, dac);
		return (ENOTSUP);
	}
	err = sof_hda_codec_verb(sc, addr, format_node, HDA_GET_PARAMETER,
	    HDA_PARAM_STREAM_FORMATS, &formats);
	if (err != 0)
		return (err);
	if ((formats & 1) == 0)
		return (ENOTSUP);
	for (nid = dac; nid != speaker; nid = parent[nid]) {
		unsigned int downstream = parent[nid];

		err = sof_hda_codec_verb(sc, addr, downstream, HDA_GET_PARAMETER,
		    HDA_PARAM_WIDGET_CAPS, &caps);
		if (err != 0)
			return (err);
		if (((caps >> 20) & 0x0f) != 3 &&
		    ((caps >> 20) & 0x0f) != 4)
			continue;
		err = sof_hda_codec_verb(sc, addr, downstream, HDA_GET_PARAMETER,
		    HDA_PARAM_CONNECTION_LENGTH, &length);
		if (err != 0)
			return (err);
		if ((length & 0x7f) <= 1)
			continue;
		if (headphone && sc->codec.route_selected[downstream] &&
		    sc->codec.route_selection[downstream] != selected[nid])
			return (EBUSY);
		if (!headphone) {
			sc->codec.route_selected[downstream] = true;
			sc->codec.route_selection[downstream] = selected[nid];
		}
	}
	left = right = 75;
	if (headphone && sc->codec.volume_available &&
	    (err = sof_hda_codec_get_volume(sc, &left, &right)) != 0)
		return (err);
	err = sof_hda_codec_configure(sc, addr, group, speaker, dac, parent,
	    selected, headphone);
	if (err != 0)
		return (err);
	err = sof_hda_codec_verb(sc, addr, dac, HDA_GET_PARAMETER,
	    HDA_PARAM_WIDGET_CAPS, &caps);
	if (err != 0)
		return (err);
	pcm = 0;
	if ((caps & 0x05) == 0x05) {
		err = sof_hda_codec_verb(sc, addr, (caps & 0x08) ? dac : group,
		    HDA_GET_PARAMETER, HDA_PARAM_OUTPUT_AMP_CAPS, &pcm);
		if (err != 0)
			return (err);
	}
	if (headphone) {
		sc->codec.hp_volume_steps = (pcm >> 8) & 0x7f;
		sc->codec.hp_volume_mute = (pcm & 0x80000000U) != 0;
	} else if (((pcm >> 8) & 0x7f) != 0) {
		sc->codec.volume_codec = addr;
		sc->codec.volume_node = dac;
		sc->codec.volume_steps = (pcm >> 8) & 0x7f;
		sc->codec.volume_mute = (pcm & 0x80000000U) != 0;
		sc->codec.volume_available = true;
	}
	err = sof_hda_codec_verb(sc, addr, speaker, HDA_GET_PARAMETER,
	    HDA_PARAM_WIDGET_CAPS, &caps);
	if (err != 0)
		return (err);
	if (headphone) {
		sc->codec.hp_codec = addr;
		sc->codec.hp_pin = speaker;
		sc->codec.hp_dac = dac;
		sc->codec.hp_stereo = (caps & 1) != 0;
	} else {
		sc->codec.pin_codec = addr;
		sc->codec.pin_node = speaker;
		sc->codec.pin_stereo = (caps & 1) != 0;
	}
	if ((caps & 0x04) != 0) {
		err = sof_hda_codec_verb(sc, addr, (caps & 0x08) ? speaker : group,
		    HDA_GET_PARAMETER, HDA_PARAM_OUTPUT_AMP_CAPS, &pcm);
		if (err != 0)
			return (err);
		if (headphone)
			sc->codec.hp_mute_available = (pcm & 0x80000000U) != 0;
		else
			sc->codec.pin_mute_available = (pcm & 0x80000000U) != 0;
	}
	if (!headphone)
		return (0);
	err = sof_hda_codec_verb(sc, addr, speaker, HDA_GET_PARAMETER,
	    HDA_PARAM_PIN_CAPS, &pin_caps);
	if (err != 0)
		return (err);
	sc->codec.hp_amp_drive = (pin_caps & 0x08) != 0;
	sc->codec.hp_presence = (pin_caps & 0x04) != 0;
	sc->codec.hp_unsol = sc->codec.hp_presence && (caps & 0x80) != 0;
	if (!sc->codec.hp_unsol)
		device_printf(sc->dev,
		    "HDA codec %u: headphone jack events unavailable\n", addr);
	if (sc->codec.hp_unsol) {
		err = sof_hda_codec_verb(sc, addr, speaker, 0x708, 0x81,
		    &response);
		if (err != 0)
			return (err);
		sof_hda_write4(sc, SOF_HDA_GCTL,
		    sof_hda_read4(sc, SOF_HDA_GCTL) | (1U << 8));
	}
	mtx_lock(&sc->mtx);
	sc->codec.hp_available = true;
	mtx_unlock(&sc->mtx);
	if (sc->codec.volume_available)
		err = sof_hda_codec_set_volume(sc, left, right, &left, &right);
	else {
		mtx_lock(&sc->codec.route_mtx);
		sc->codec.master_left = sc->codec.master_right = 75;
		err = sof_hda_codec_update_jack(sc);
		mtx_unlock(&sc->codec.route_mtx);
	}
	if (err != 0)
		return (err);
	if (sc->codec.hp_unsol) {
		mtx_lock(&sc->mtx);
		bus_write_1(sc->hda_res, HDA_RIRBSTS, 0x05);
		bus_write_1(sc->hda_res, HDA_RIRBCTL, HDA_RING_RUN | 0x01);
		if (!sc->suspended)
			sof_hda_write4(sc, SOF_HDA_INTCTL,
			    sof_hda_read4(sc, SOF_HDA_INTCTL) |
			    SOF_HDA_INTCTL_CIE);
		if (!sc->suspended)
			taskqueue_enqueue(taskqueue_thread, &sc->codec.jack_task);
		mtx_unlock(&sc->mtx);
	}
	return (0);
}

static int
sof_codec_verb16(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint8_t verb, uint16_t payload, uint32_t *response)
{
	return (sof_hda_codec_verb(sc, addr, nid,
	    ((uint16_t)verb << 8) | (payload >> 8), payload & 0xff, response));
}

int
sof_hda_codec_get_volume(struct sof_softc *sc, unsigned *left, unsigned *right)
{
	struct sof_hda_codec *codec = &sc->codec;
	uint32_t response;
	unsigned values[2], channel;
	int err;

	if (!codec->volume_available || left == NULL || right == NULL)
		return (ENXIO);
	for (channel = 0; channel < 2; channel++) {
		err = sof_codec_verb16(sc, codec->volume_codec, codec->volume_node,
		    0xb, 0x8000 | (channel == 0 ? 0x2000 : 0), &response);
		if (err != 0)
			return (err);
		values[channel] = (response & 0x80) ? 0 :
		    MIN(100U, ((response & 0x7f) * 100U + codec->volume_steps / 2) /
		    codec->volume_steps);
	}
	*left = values[0];
	*right = values[1];
	return (0);
}

int
sof_hda_codec_set_volume(struct sof_softc *sc, unsigned left, unsigned right,
    unsigned *actual_left, unsigned *actual_right)
{
	struct sof_hda_codec *codec = &sc->codec;
	unsigned values[2], channel, gain, node, count, steps;
	uint32_t response;
	uint16_t payload;
	bool mute;
	int err;

	if (!codec->volume_available)
		return (ENXIO);
	mtx_lock(&codec->route_mtx);
	values[0] = MIN(left, 100U);
	values[1] = MIN(right, 100U);
	count = codec->hp_available && codec->hp_dac != codec->volume_node &&
	    codec->hp_volume_steps != 0 ? 2 : 1;
	for (node = 0; node < count; node++) {
		steps = node == 0 ? codec->volume_steps : codec->hp_volume_steps;
		mute = node == 0 ? codec->volume_mute : codec->hp_volume_mute;
		for (channel = 0; channel < 2; channel++) {
			gain = (values[channel] * steps + 50) / 100;
			payload = 0x8000 | (channel == 0 ? 0x2000 : 0x1000) | gain;
			if (values[channel] == 0 && mute)
				payload |= 0x80;
			err = sof_codec_verb16(sc, node == 0 ? codec->volume_codec :
			    codec->hp_codec, node == 0 ? codec->volume_node : codec->hp_dac,
			    0x3, payload, &response);
			if (err == 0)
				err = sof_codec_verb16(sc, node == 0 ? codec->volume_codec :
				    codec->hp_codec, node == 0 ? codec->volume_node : codec->hp_dac,
				    0xb, 0x8000 | (channel == 0 ? 0x2000 : 0), &response);
			if (err != 0 || (response & 0xff) != (payload & 0xff)) {
				err = err != 0 ? err : EIO;
				goto out;
			}
		}
	}
	codec->master_left = values[0];
	codec->master_right = values[1];
	err = sof_hda_codec_update_jack(sc);
	if (err == 0)
		err = sof_hda_codec_get_volume(sc, actual_left, actual_right);
out:
	mtx_unlock(&codec->route_mtx);
	return (err);
}

static int
sof_codec_switch_pin(struct sof_softc *sc, uint8_t addr, uint8_t pin,
    bool stereo, bool amp_mute, bool active, bool headphone)
{
	struct sof_hda_codec *codec = &sc->codec;
	uint32_t response;
	uint16_t payload;
	unsigned channel;
	bool muted;
	int err;

	if (!amp_mute) {
		err = sof_hda_codec_verb(sc, addr, pin, 0xf07, 0, &response);
		if (err != 0)
			return (err);
		muted = !active || (codec->master_left == 0 &&
		    codec->master_right == 0);
		return (sof_codec_set8(sc, addr, pin, 0x707, 0xf07,
		    muted ? (response & ~0x40) : (response | 0x40), 0x40));
	}
	for (channel = 0; channel < (stereo ? 2U : 1U); channel++) {
		err = sof_codec_verb16(sc, addr, pin, 0xb,
		    0x8000 | (channel == 0 ? 0x2000 : 0), &response);
		if (err != 0)
			return (err);
		muted = !active || (stereo ?
		    (channel == 0 ? codec->master_left : codec->master_right) == 0 :
		    codec->master_left == 0 && codec->master_right == 0);
		payload = 0x8000 | (channel == 0 ? 0x2000 : 0x1000) |
		    (response & 0x7f) | (muted ? 0x80 : 0);
		err = sof_codec_verb16(sc, addr, pin, 0x3, payload, &response);
		if (err == 0)
			err = sof_codec_verb16(sc, addr, pin, 0xb,
			    0x8000 | (channel == 0 ? 0x2000 : 0), &response);
		if (err != 0 || (response & 0xff) != (payload & 0xff))
			return (err != 0 ? err : EIO);
		SOF_TRACE(sc, "%s pin amp channel=%u readback=0x%02x\n",
		    headphone ? "headphone" : "speaker", channel, response & 0xff);
	}
	return (0);
}

static void
sof_hda_codec_trace_mic(struct sof_softc *sc)
{
	struct sof_hda_codec *codec = &sc->codec;
	uint32_t response, length;
	unsigned int index, channel, nid;
	int err;

	if (sof_debug < 2)
		return;
	for (nid = 0x19; nid <= 0x1a; nid++) {
		err = sof_hda_codec_verb(sc, codec->mic_codec, nid,
		    HDA_GET_CONFIG_DEFAULT, 0, &response);
		if (err == 0)
			SOF_TRACE(sc, "HDA mic pin 0x%02x config=0x%08x\n", nid, response);
		err = sof_hda_codec_verb(sc, codec->mic_codec, nid, 0xf07, 0, &response);
		if (err == 0)
			SOF_TRACE(sc, "HDA mic pin 0x%02x control=0x%02x\n", nid, response & 0xff);
		for (channel = 0; channel < 2; channel++) {
			err = sof_codec_verb16(sc, codec->mic_codec, nid, 0xb,
			    channel == 0 ? 0x2000 : 0, &response);
			if (err == 0)
				SOF_TRACE(sc, "HDA mic pin 0x%02x amp channel=%u readback=0x%02x\n",
				    nid, channel, response & 0xff);
		}
	}
	for (nid = 0x22; nid <= 0x23; nid++) {
		err = sof_hda_codec_verb(sc, codec->mic_codec, nid, HDA_GET_PARAMETER,
		    HDA_PARAM_CONNECTION_LENGTH, &length);
		if (err != 0)
			continue;
		for (index = 0; index < MIN(length & 0x7f, 16U); index++) {
			for (channel = 0; channel < 2; channel++) {
				err = sof_codec_verb16(sc, codec->mic_codec, nid, 0xb,
				    (channel == 0 ? 0x2000 : 0) | index, &response);
				if (err == 0)
					SOF_TRACE(sc, "HDA mic mixer 0x%02x input=%u channel=%u readback=0x%02x\n",
					    nid, index, channel, response & 0xff);
			}
		}
	}
	for (nid = 0x08; nid <= 0x09; nid++) {
		for (channel = 0; channel < 2; channel++) {
			err = sof_codec_verb16(sc, codec->mic_codec, nid, 0xb,
			    channel == 0 ? 0x2000 : 0, &response);
			if (err == 0)
				SOF_TRACE(sc, "HDA mic ADC 0x%02x channel=%u readback=0x%02x\n",
				    nid, channel, response & 0xff);
		}
	}
}

static int
sof_hda_codec_update_jack(struct sof_softc *sc)
{
	struct sof_hda_codec *codec = &sc->codec;
	uint32_t response;
	bool plugged, mic_plugged, jack_changed;
	int err;

	mtx_assert(&codec->route_mtx, MA_OWNED);
	plugged = false;
	if (codec->hp_available && codec->hp_presence) {
		err = sof_hda_codec_verb(sc, codec->hp_codec, codec->hp_pin,
		    0xf09, 0, &response);
		if (err != 0)
			return (err);
		plugged = (response & 0x80000000U) != 0;
	}
	if (codec->hp_available && (!codec->jack_known ||
	    plugged != codec->hp_plugged))
		SOF_INFO(sc, "HDA codec %u: headphone %s\n", codec->hp_codec,
		    plugged ? "plugged" : "unplugged");
	jack_changed = !codec->jack_known || codec->hp_plugged != plugged;
	codec->hp_plugged = plugged;
	codec->jack_known = true;
	if (codec->mic_available) {
		if (!codec->mic_jack_known || jack_changed) {
			codec->mic_auto_detected = false;
			err = sof_codec_quirk_run(sc, SOF_CODEC_QUIRK_JACK_UPDATE, plugged);
			if (err != 0) {
				device_printf(sc->dev, "HDA codec %u: headset detection failed: %d\n",
				    codec->mic_codec, err);
				codec->mic_auto_detected = false;
				atomic_store_rel_int(&codec->headset_mic_plugged, 0);
				return (err);
			} else {
				codec->mic_jack_known = true;
			}
		}
		mic_plugged = plugged && codec->mic_auto_detected;
		if (plugged && codec->headset_mic_mode == 1)
			mic_plugged = true;
		if (codec->headset_mic_mode == 0)
			mic_plugged = false;
		if (atomic_load_acq_int(&codec->headset_mic_plugged) != mic_plugged)
			SOF_INFO(sc, "HDA codec %u: headset mic %s\n",
			    codec->mic_codec, mic_plugged ? "plugged" : "unplugged");
		atomic_store_rel_int(&codec->headset_mic_plugged, mic_plugged);
		if (jack_changed && plugged)
			sof_hda_codec_trace_mic(sc);
	}
	if (codec->hp_available && !plugged) {
		err = sof_codec_switch_pin(sc, codec->hp_codec, codec->hp_pin,
		    codec->hp_stereo, codec->hp_mute_available, false, true);
		if (err != 0)
			return (err);
	}
	if (codec->pin_node != 0) {
		err = sof_codec_switch_pin(sc, codec->pin_codec, codec->pin_node,
		    codec->pin_stereo, codec->pin_mute_available, !plugged, false);
		if (err != 0)
			return (err);
	}
	if (codec->hp_available && plugged)
		return (sof_codec_switch_pin(sc, codec->hp_codec, codec->hp_pin,
		    codec->hp_stereo, codec->hp_mute_available, true, true));
	return (0);
}

int
sof_hda_codec_set_headset_mode(struct sof_softc *sc, int mode)
{
	int err;

	if (mode < -1 || mode > 1)
		return (EINVAL);
	mtx_lock(&sc->mtx);
	sc->saved_headset_mic_mode = mode;
	if (sc->suspended || sc->quiescing || !sc->codec.initialized) {
		mtx_unlock(&sc->mtx);
		return (0);
	}
	sc->active_ops++;
	mtx_unlock(&sc->mtx);
	mtx_lock(&sc->codec.route_mtx);
	if (sc->codec.headset_mic_mode != mode)
		sc->codec.mic_jack_known = false;
	sc->codec.headset_mic_mode = mode;
	err = sc->codec.mic_available ? sof_hda_codec_update_jack(sc) : 0;
	mtx_unlock(&sc->codec.route_mtx);
	mtx_lock(&sc->mtx);
	if (--sc->active_ops == 0)
		cv_broadcast(&sc->quiesce_cv);
	mtx_unlock(&sc->mtx);
	return (err);
}

void
sof_hda_codec_set_mic_gain(struct sof_softc *sc, unsigned left, unsigned right)
{
	struct sof_hda_codec *codec = &sc->codec;
	unsigned int values[2], channel, gain;
	uint32_t response;
	uint16_t payload;
	int err = 0;

	if (!codec->mic_available)
		return;
	values[0] = MIN(left, 100U);
	values[1] = MIN(right, 100U);
	mtx_lock(&codec->route_mtx);
	for (channel = 0; channel < 2; channel++) {
		gain = values[channel] == 0 ? 0x80 : codec->mic_adc_zero_step +
		    ((values[channel] - 1) * (codec->mic_adc_max_step -
		    codec->mic_adc_zero_step) + 49) / 99;
		payload = 0x4000 | (channel == 0 ? 0x2000 : 0x1000) | gain;
		err = sof_codec_verb16(sc, codec->mic_codec, codec->mic_adc,
		    0x3, payload, &response);
		if (err == 0)
			err = sof_codec_verb16(sc, codec->mic_codec, codec->mic_adc,
			    0xb, channel == 0 ? 0x2000 : 0, &response);
		if (err == 0 && (response & 0xff) != (payload & 0xff))
			err = EIO;
		if (err != 0)
			break;
		SOF_TRACE(sc, "HDA headset mic ADC channel=%u gain readback=0x%02x\n",
		    channel, response & 0xff);
	}
	mtx_unlock(&codec->route_mtx);
	if (err != 0)
		device_printf(sc->dev, "HDA headset mic gain update failed: %d\n", err);
}

static void
sof_hda_jack_task(void *arg, int pending)
{
	struct sof_softc *sc = arg;
	struct sof_hda_codec *codec = &sc->codec;
	struct sof_rirb_entry *entries;
	uint32_t extended;
	uint16_t wp;
	bool update;
	int err;

	(void)pending;
	mtx_lock(&sc->mtx);
	if (sc->suspended || !codec->hp_available) {
		mtx_unlock(&sc->mtx);
		return;
	}
	sc->active_ops++;
	mtx_unlock(&sc->mtx);
	mtx_lock(&codec->mtx);
	update = codec->jack_pending;
	codec->jack_pending = false;
	wp = bus_read_2(sc->hda_res, HDA_RIRBWP) & 0xff;
	if (atomic_load_acq_int(&codec->rirb_overrun) != 0 ||
	    wp >= codec->rirb_size) {
		codec->failed = true;
		update = false;
		device_printf(sc->dev, "HDA codec RIRB overrun or invalid write pointer\n");
	} else {
		entries = codec->rirb_kva;
		bus_dmamap_sync(codec->dma_tag, codec->rirb_map, BUS_DMASYNC_POSTREAD);
		while (codec->rirb_rp != wp) {
			codec->rirb_rp = (codec->rirb_rp + 1) % codec->rirb_size;
			extended = le32toh(entries[codec->rirb_rp].extended);
			if ((extended & HDA_RIRB_UNSOL) != 0 &&
			    (extended & 0x0f) == codec->hp_codec)
				update = true;
		}
		bus_dmamap_sync(codec->dma_tag, codec->rirb_map, BUS_DMASYNC_PREREAD);
	}
	mtx_unlock(&codec->mtx);
	if (update) {
		mtx_lock(&codec->route_mtx);
		err = sof_hda_codec_update_jack(sc);
		mtx_unlock(&codec->route_mtx);
		if (err != 0)
			device_printf(sc->dev, "HDA headphone jack update failed: %d\n", err);
	}
	mtx_lock(&sc->mtx);
	if (--sc->active_ops == 0)
		cv_broadcast(&sc->quiesce_cv);
	mtx_unlock(&sc->mtx);
}

static int
sof_codec_set8(struct sof_softc *sc, uint8_t addr, uint8_t nid,
    uint16_t set_verb, uint16_t get_verb, uint8_t value, uint8_t mask)
{
	uint32_t response;
	int err;

	err = sof_hda_codec_verb(sc, addr, nid, set_verb, value, &response);
	if (err == 0)
		err = sof_hda_codec_verb(sc, addr, nid, get_verb, 0, &response);
	if (err != 0)
		return (err);
	SOF_TRACE(sc, "HDA codec %u node 0x%02x: verb 0x%03x readback=0x%08x\n",
	    addr, nid, get_verb, response);
	return (((response ^ value) & mask) == 0 ? 0 : EIO);
}

static int
sof_codec_power_d0(struct sof_softc *sc, uint8_t addr, uint8_t nid)
{
	uint32_t response;
	int err, elapsed;

	err = sof_hda_codec_verb(sc, addr, nid, 0x705, 0, &response);
	if (err != 0)
		return (err);
	for (elapsed = 0; elapsed < 100000; elapsed += 1000) {
		err = sof_hda_codec_verb(sc, addr, nid, 0xf05, 0, &response);
		if (err != 0)
			return (err);
		if ((response & 0xff) == 0) {
			SOF_TRACE(sc, "HDA codec %u node 0x%02x: power readback=0x%08x\n",
			    addr, nid, response);
			return (0);
		}
		DELAY(1000);
	}
	device_printf(sc->dev, "HDA codec %u node 0x%02x: D0 timeout, state=0x%08x\n",
	    addr, nid, response);
	return (ETIMEDOUT);
}

static int
sof_codec_amp(struct sof_softc *sc, uint8_t addr, uint8_t group, uint8_t nid,
    uint32_t caps, bool input, uint8_t index)
{
	uint32_t amp_caps, response;
	uint16_t set, get;
	unsigned int gain, channel, channels;
	int err;

	if (input && index > 15)
		return (ENOTSUP);
	err = sof_hda_codec_verb(sc, addr, (caps & 0x08) ? nid : group,
	    HDA_GET_PARAMETER, input ? HDA_PARAM_INPUT_AMP_CAPS :
	    HDA_PARAM_OUTPUT_AMP_CAPS, &amp_caps);
	if (err != 0)
		return (err);
	gain = ((amp_caps >> 8) & 0x7f) * 3 / 4;
	set = (input ? 0x4000 : 0x8000) | 0x3000 |
	    ((uint16_t)index << 8) | gain;
	err = sof_codec_verb16(sc, addr, nid, 0x3, set, &response);
	if (err != 0)
		return (err);
	channels = (caps & 1) ? 2 : 1;
	for (channel = 0; channel < channels; channel++) {
		get = (input ? 0 : 0x8000) | (channel == 0 ? 0x2000 : 0) |
		    ((uint16_t)index << 8);
		err = sof_codec_verb16(sc, addr, nid, 0xb, get, &response);
		if (err != 0)
			return (err);
		SOF_TRACE(sc, "HDA codec %u node 0x%02x %s amp index=%u channel=%u readback=0x%02x\n",
		    addr, nid, input ? "input" : "output", index, channel,
		    response & 0xff);
		if ((response & 0xff) != gain)
			return (EIO);
	}
	return (0);
}

static int
sof_hda_codec_configure_mic(struct sof_softc *sc, uint8_t addr, uint8_t group,
    unsigned int mic_index)
{
	struct sof_hda_codec *codec = &sc->codec;
	uint32_t caps, pin_caps, amp_caps, response;
	uint8_t nodes[] = { 0x08, 0x23, 0x19 };
	unsigned int index, gain, channel, zero_step, max_step, step_cdb;
	int err;

	(void)group;
	if (mic_index > 15)
		return (EINVAL);
	for (index = 0; index < nitems(nodes); index++) {
		err = sof_hda_codec_verb(sc, addr, nodes[index], HDA_GET_PARAMETER,
		    HDA_PARAM_WIDGET_CAPS, &caps);
		if (err != 0)
			return (err);
		if ((caps & 0x400) != 0 &&
		    (err = sof_codec_power_d0(sc, addr, nodes[index])) != 0)
			return (err);
	}
	err = sof_hda_codec_verb(sc, addr, 0x19, HDA_GET_PARAMETER,
	    HDA_PARAM_PIN_CAPS, &pin_caps);
	if (err != 0 || (pin_caps & 0x20) == 0 || (pin_caps & 0x1000) == 0)
		return (err != 0 ? err : ENOTSUP);
	if (codec->mic_codec_id == 0x10ec0255) {
		err = sof_hda_codec_verb(sc, addr, 0x19, HDA_GET_PARAMETER,
		    HDA_PARAM_INPUT_AMP_CAPS, &amp_caps);
		if (err != 0)
			return (err);
		gain = MIN(2U, (amp_caps >> 8) & 0x7f);
		err = sof_codec_verb16(sc, addr, 0x19, 0x3, 0x7000 | gain,
		    &response);
		if (err != 0)
			return (err);
	}
	err = sof_codec_verb16(sc, addr, 0x23, 0x3,
	    0x7000 | (mic_index << 8), &response);
	for (channel = 0; err == 0 && channel < 2; channel++) {
		err = sof_codec_verb16(sc, addr, 0x23, 0xb,
		    (channel == 0 ? 0x2000 : 0) | mic_index, &response);
		if (err == 0 && (response & 0x80) != 0)
			err = EIO;
	}
	if (err == 0)
		err = sof_hda_codec_verb(sc, addr, 0x08, HDA_GET_PARAMETER,
		    HDA_PARAM_INPUT_AMP_CAPS, &amp_caps);
	if (err != 0)
		return (err);
	max_step = (amp_caps >> 8) & 0x7f;
	zero_step = MIN(amp_caps & 0x7f, max_step);
	step_cdb = (((amp_caps >> 16) & 0x7f) + 1U) * 25U;
	gain = zero_step;
	err = sof_codec_verb16(sc, addr, 0x08, 0x3, 0x7000 | gain, &response);
	if (err == 0)
		err = sof_codec_set8(sc, addr, 0x08, 0x706, 0xf06, 0x30, 0xff);
	if (err == 0)
		err = sof_codec_verb16(sc, addr, 0x08, 0x2,
		    HDA_PCM_48K_24BIT_STEREO, &response);
	if (err == 0)
		err = sof_codec_verb16(sc, addr, 0x08, 0xa, 0, &response);
	if (err != 0 || (response & 0xffff) != HDA_PCM_48K_24BIT_STEREO)
		return (err != 0 ? err : EIO);
	err = sof_codec_set8(sc, addr, 0x19, 0x707, 0xf07, 0x24, 0x27);
	if (err != 0)
		return (err);
	codec->mic_codec = addr;
	codec->mic_pin = 0x19;
	codec->mic_mixer = 0x23;
	codec->mic_adc = 0x08;
	codec->mic_adc_zero_step = zero_step;
	codec->mic_adc_max_step = MIN(max_step, zero_step + 2250U / step_cdb);
	codec->mic_available = true;
	SOF_INFO(sc, "HDA codec %u: headset mic pin=0x%02x ADC=0x%02x\n",
	    addr, codec->mic_pin, codec->mic_adc);
	return (0);
}

static int
sof_hda_codec_configure(struct sof_softc *sc, uint8_t addr, uint8_t group,
    uint8_t speaker, uint8_t dac, const uint8_t *parent,
	const uint8_t *selected, bool headphone)
{
	uint32_t caps, pin_caps, response, length;
	unsigned int nid, downstream, type;
	int err;

	err = sof_codec_power_d0(sc, addr, group);
	if (err != 0)
		return (err);
	for (nid = dac;; nid = parent[nid]) {
		err = sof_hda_codec_verb(sc, addr, nid, HDA_GET_PARAMETER,
		    HDA_PARAM_WIDGET_CAPS, &caps);
		if (err != 0)
			return (err);
		if ((caps & 0x400) != 0 &&
		    (err = sof_codec_power_d0(sc, addr, nid)) != 0)
			return (err);
		if (nid == speaker)
			break;
	}
	err = sof_codec_set8(sc, addr, dac, 0x706, 0xf06, 0x20, 0xff);
	if (err != 0)
		return (err);
	err = sof_codec_verb16(sc, addr, dac, 0x2,
	    HDA_PCM_48K_24BIT_STEREO, &response);
	if (err == 0)
		err = sof_codec_verb16(sc, addr, dac, 0xa, 0, &response);
	if (err != 0)
		return (err);
	SOF_TRACE(sc, "HDA codec %u DAC 0x%02x: format readback=0x%04x\n",
	    addr, dac, response & 0xffff);
	if ((response & 0xffff) != HDA_PCM_48K_24BIT_STEREO)
		return (EIO);
	for (nid = dac;; nid = downstream) {
		err = sof_hda_codec_verb(sc, addr, nid, HDA_GET_PARAMETER,
		    HDA_PARAM_WIDGET_CAPS, &caps);
		if (err != 0)
			return (err);
		if ((caps & 0x04) != 0 &&
		    (err = sof_codec_amp(sc, addr, group, nid, caps, false, 0)) != 0)
			return (err);
		if (nid == speaker)
			break;
		downstream = parent[nid];
		err = sof_hda_codec_verb(sc, addr, downstream, HDA_GET_PARAMETER,
		    HDA_PARAM_WIDGET_CAPS, &caps);
		if (err != 0)
			return (err);
		type = (caps >> 20) & 0x0f;
		if (type == 3 || type == 4) {
			err = sof_hda_codec_verb(sc, addr, downstream,
			    HDA_GET_PARAMETER, HDA_PARAM_CONNECTION_LENGTH, &length);
			if (err != 0)
				return (err);
			if ((length & 0x7f) > 1 &&
			    (err = sof_codec_set8(sc, addr, downstream, 0x701,
			    0xf01, selected[nid], 0xff)) != 0)
				return (err);
		}
		if ((caps & 0x02) != 0 &&
		    (err = sof_codec_amp(sc, addr, group, downstream, caps, true,
		    selected[nid])) != 0)
			return (err);
	}
	err = sof_hda_codec_verb(sc, addr, speaker, HDA_GET_PARAMETER,
	    HDA_PARAM_PIN_CAPS, &pin_caps);
	if (err != 0)
		return (err);
	if ((pin_caps & 0x10000) != 0) {
		err = sof_hda_codec_verb(sc, addr, speaker, 0xf0c, 0, &response);
		if (err == 0)
			err = sof_codec_set8(sc, addr, speaker, 0x70c, 0xf0c,
			    (response & 0xff) | 0x02, 0x02);
		if (err != 0)
			return (err);
	}
	err = sof_hda_codec_verb(sc, addr, speaker, 0xf07, 0, &response);
	if (err == 0)
		err = sof_codec_set8(sc, addr, speaker, 0x707, 0xf07,
		    (response & 0xff) | 0x40 |
		    (headphone && (pin_caps & 0x08) ? 0x80 : 0),
		    0x40 | (headphone && (pin_caps & 0x08) ? 0x80 : 0));
	if (err == 0)
		SOF_INFO(sc, "HDA codec %u: %s pin=0x%02x DAC=0x%02x configured\n",
		    addr, headphone ? "headphone" : "speaker", speaker, dac);
	return (err);
}