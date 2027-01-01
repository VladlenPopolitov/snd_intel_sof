/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Vladlen Popolitov
 */

#include "sof.h"
#include "sof_ipc4.h"
#include <sys/fcntl.h>
#include <sys/namei.h>
#include <sys/proc.h>
#include <sys/taskqueue.h>
#include <sys/vnode.h>
#include <contrib/dev/acpica/include/acpi.h>

/* PCI & HDA Controller Tuning Bits */
#define SOF_PCI_PGCTL_LSRMD_DIS		(1U << 2)
#define SOF_PCI_CGCTL_MISCBDCGE_DIS	(1U << 1)
#define SOF_HDA_EM2_LFLPU		(1U << 13)
#define SOF_HDA_LTRP_ACTIVE_NS		95U
#define SOF_HDA_LTRP_MASK		0x3fU

/* HDA Stream Format Register (SD_FMT) Bitfields */
#define SOF_HDA_FMT_BASE_48KHZ		(0U << 14)
#define SOF_HDA_FMT_BITS_16		(1U << 4)
#define SOF_HDA_FMT_BITS_24		(3U << 4)
#define SOF_HDA_FMT_BITS_32		(4U << 4)
#define SOF_HDA_FMT_CHAN(ch)		(((ch) - 1U) & 0x0fU)
#define SOF_HDA_SD_TAG_SHIFT		20
#define SOF_HDA_SD_TAG_MASK		0x000fffffU
#define SOF_HDA_SD_STREAM_BIT(idx)	(1U << (idx))

/* cAVS ROM Loader IPC & Status Constants */
#define SOF_ROM_IPC_LOAD_FW		0x81000000U
#define SOF_ROM_IPC_TAG_SHIFT		12
#define SOF_ROM_STATUS_MASK		0x00ffffffU
#define SOF_ROM_STATUS_READY		1U
#define SOF_ROM_STATUS_FW_ENTERED	5U
#define SOF_ROM_LOADER_TAG		4U
#define SOF_CAPTURE_STREAM_TAG		1U
#define SOF_HDA_CAPTURE_HOST_TAG	2U
#define SOF_HDA_CAPTURE_STREAM_TAG	3U
#define SOF_HDA_CAPTURE_LINK_INDEX	2U
#define SOF_PLAYBACK_STREAM_TAG		2U
#define SOF_PLAYBACK_HOST_STREAM_TAG	1U
#define SOF_PLAYBACK_RING_SIZE		SOF_DMA_AUDIO_SIZE
#define SOF_PLAYBACK_TABLE_OFF		0U
#define SOF_PLAYBACK_BDL_OFF		PAGE_SIZE
#define SOF_PLAYBACK_AUDIO_OFF		(2U * PAGE_SIZE)
#define SOF_PLAYBACK_DMA_SIZE		(SOF_PLAYBACK_AUDIO_OFF + SOF_PLAYBACK_RING_SIZE)
#define SOF_HDA_SD0_IDX			0U
#define SOF_HDA_SD7_IDX			7U
#define SOF_HDA_DPIB(idx)		(0x1084U + 0x20U * (idx))
#define SOF_HDA_PPHC_LDPL(idx)		(0x818U + 0x10U * (idx))
#define SOF_HDA_BDL_ENTRIES		(SOF_DMA_AUDIO_SIZE / PAGE_SIZE)

/* Firmware Manifest & Timeout Constants */
#define SOF_CPD_MAGIC			"$CPD"
#define SOF_CPD_MAGIC_LEN		4
#define SOF_FW_MANIFEST_SCAN_MAX	16384
#define SOF_FW_BLOB_MAX_SIZE		(16U * 1024U * 1024U)
#define SOF_FW_READY_MAX_SIZE		512
#define SOF_FW_READY_VER_OFF		12
#define SOF_FW_READY_ABI_OFF		64
#define SOF_FW_READY_INBOX_OFF		80
#define SOF_FW_READY_DEBUG_OFF		96
#define SOF_CAVS25_INBOX_FALLBACK	0xa0000U
#define SOF_BITS_PER_BYTE		8U

#define SOF_POLL_STEP_US		10
#define SOF_TIMEOUT_SHORT_US		50000
#define SOF_TIMEOUT_ROM_READY_US	300000
#define SOF_TIMEOUT_IPC_ACK_US		500000
#define SOF_TIMEOUT_FW_READY_US		2000000
#define SOF_TIMEOUT_FW_XFER_US		3000000
#define SOF_HDA_CRST_SETTLE_US		1000

#define SOF_NHLT_HEADER_SIZE		36U
#define SOF_NHLT_ENDPOINT_SIZE		19U
#define SOF_NHLT_FORMAT_SIZE		40U

static uint32_t
sof_nhlt_read32(const uint8_t *data)
{
	return ((uint32_t)data[0] | ((uint32_t)data[1] << 8) |
	    ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24));
}

static uint8_t
sof_nhlt_parse(const uint8_t *data, size_t length)
{
	size_t offset, end, pos;
	uint32_t endpoint_length, config_size;
	unsigned endpoints, formats, endpoint, format, channels;
	uint8_t result = 0;

	if (length < SOF_NHLT_HEADER_SIZE + 1)
		return (0);
	endpoints = data[SOF_NHLT_HEADER_SIZE];
	offset = SOF_NHLT_HEADER_SIZE + 1;
	for (endpoint = 0; endpoint < endpoints; endpoint++) {
		if (length - offset < SOF_NHLT_ENDPOINT_SIZE + 4)
			return (0);
		endpoint_length = sof_nhlt_read32(data + offset);
		if (endpoint_length < SOF_NHLT_ENDPOINT_SIZE + 5 ||
		    endpoint_length > length - offset)
			return (0);
		end = offset + endpoint_length;
		config_size = sof_nhlt_read32(data + offset + SOF_NHLT_ENDPOINT_SIZE);
		pos = offset + SOF_NHLT_ENDPOINT_SIZE + 4;
		if (config_size > end - pos || end - pos - config_size < 1)
			return (0);
		pos += config_size;
		formats = data[pos++];
		for (format = 0; format < formats; format++) {
			if (end - pos < SOF_NHLT_FORMAT_SIZE + 4)
				return (0);
			channels = (unsigned)data[pos + 2] |
			    ((unsigned)data[pos + 3] << 8);
			config_size = sof_nhlt_read32(data + pos + SOF_NHLT_FORMAT_SIZE);
			pos += SOF_NHLT_FORMAT_SIZE + 4;
			if (config_size > end - pos)
				return (0);
			if (data[offset + 4] == 2 && data[offset + 17] == 1 &&
			    (channels == 1 || channels == 2 || channels == 4))
				result |= (uint8_t)channels;
			pos += config_size;
		}
		offset = end;
	}
	return (result);
}

struct sof_nhlt_dmic_format_info {
	uint32_t rate;
	uint32_t bits;
	uint32_t config_size;
	bool found;
};

static size_t
sof_nhlt_copy_dmic_config(const uint8_t *data, size_t length,
    unsigned wanted_channels, uint8_t *output, size_t capacity,
    struct sof_nhlt_dmic_format_info *info)
{
	const uint8_t *selected;
	size_t offset, end, pos, selected_size;
	uint32_t endpoint_length, config_size;
	unsigned endpoints, formats, endpoint, format, channels, bits;

	if (length < SOF_NHLT_HEADER_SIZE + 1)
		return (0);
	selected = NULL;
	selected_size = 0;
	endpoints = data[SOF_NHLT_HEADER_SIZE];
	offset = SOF_NHLT_HEADER_SIZE + 1;
	for (endpoint = 0; endpoint < endpoints; endpoint++) {
		if (length - offset < SOF_NHLT_ENDPOINT_SIZE + 4)
			return (0);
		endpoint_length = sof_nhlt_read32(data + offset);
		if (endpoint_length < SOF_NHLT_ENDPOINT_SIZE + 5 ||
		    endpoint_length > length - offset)
			return (0);
		end = offset + endpoint_length;
		config_size = sof_nhlt_read32(data + offset + SOF_NHLT_ENDPOINT_SIZE);
		pos = offset + SOF_NHLT_ENDPOINT_SIZE + 4;
		if (config_size > end - pos || end - pos - config_size < 1)
			return (0);
		pos += config_size;
		formats = data[pos++];
		for (format = 0; format < formats; format++) {
			if (end - pos < SOF_NHLT_FORMAT_SIZE + 4)
				return (0);
			channels = (unsigned)data[pos + 2] |
			    ((unsigned)data[pos + 3] << 8);
			bits = (unsigned)data[pos + 14] |
			    ((unsigned)data[pos + 15] << 8);
			config_size = sof_nhlt_read32(data + pos + SOF_NHLT_FORMAT_SIZE);
			if (info != NULL && data[offset + 4] == 2 &&
			    data[offset + 17] == 1 && channels == wanted_channels &&
			    (!info->found || (info->bits != 32 && bits == 32 &&
			    sof_nhlt_read32(data + pos + 4) == 48000))) {
				info->rate = sof_nhlt_read32(data + pos + 4);
				info->bits = bits;
				info->config_size = config_size;
				info->found = true;
			}
			if (selected == NULL && data[offset + 4] == 2 &&
			    data[offset + 17] == 1 && channels == wanted_channels &&
			    sof_nhlt_read32(data + pos + 4) == 48000 && bits == 32 &&
			    config_size != 0 && config_size <= capacity) {
				selected = data + pos + SOF_NHLT_FORMAT_SIZE + 4;
				selected_size = config_size;
			}
			pos += SOF_NHLT_FORMAT_SIZE + 4;
			if (config_size > end - pos)
				return (0);
			pos += config_size;
		}
		offset = end;
	}
	if (selected != NULL)
		memcpy(output, selected, selected_size);
	return (selected_size);
}

uint8_t
sof_nhlt_detect_dmic_channels(struct sof_softc *sc)
{
	ACPI_TABLE_HEADER *header = NULL;
	ACPI_STATUS status;
	struct sof_nhlt_dmic_format_info format = { 0 };
	uint8_t channels;

	sc->nhlt_dmic_mask = 0;
	sc->nhlt_dmic_config_size = 0;
	status = AcpiGetTable("NHLT", 0, &header);
	if (ACPI_FAILURE(status) || header == NULL) {
		SOF_INFO(sc, "ACPI NHLT: table unavailable\n");
		return (0);
	}
	if (header->Length < SOF_NHLT_HEADER_SIZE + 1) {
		SOF_INFO(sc, "ACPI NHLT: table too short\n");
		AcpiPutTable(header);
		return (0);
	}
	sc->nhlt_dmic_mask = sof_nhlt_parse((const uint8_t *)header,
	    header->Length);
	channels = (sc->nhlt_dmic_mask & 4) ? 4 :
	    (sc->nhlt_dmic_mask & 2) ? 2 :
	    (sc->nhlt_dmic_mask & 1) ? 1 : 0;
	if (channels != 0)
		sc->nhlt_dmic_config_size = sof_nhlt_copy_dmic_config(
		    (const uint8_t *)header, header->Length, channels,
		    sc->nhlt_dmic_config, sizeof(sc->nhlt_dmic_config), &format);
	AcpiPutTable(header);
	if (channels != 0)
		SOF_INFO(sc, "ACPI NHLT: detected %u-channel DMIC capture endpoint (format mask=0x%02x)\n",
		    channels, sc->nhlt_dmic_mask);
	else
		SOF_INFO(sc, "ACPI NHLT: no supported DMIC capture endpoint\n");
	SOF_DBG(sc, "ACPI NHLT: 48kHz 32-bit DMIC configuration size=%zu\n",
	    sc->nhlt_dmic_config_size);
	if (format.found)
		SOF_DBG(sc, "ACPI NHLT: selected %u-channel format rate=%u bits=%u config=%u\n",
		    channels, format.rate, format.bits, format.config_size);
	return (channels);
}

struct sof_blob_load_task {
	struct task task;
	struct sof_softc *sc;
	struct sof_fw_blob *blob;
	const char *name;
	const char *ext;
	char path[MAXPATHLEN];
	int error;
};

static int
sof_read_blob_file(const char *path, struct sof_fw_blob *blob)
{
	struct nameidata nd;
	struct thread *td = curthread;
	struct vattr attr;
	void *buffer = NULL;
	size_t resid;
	int error, flags;

	NDINIT(&nd, LOOKUP, FOLLOW, UIO_SYSSPACE, path);
	flags = FREAD;
	error = vn_open(&nd, &flags, 0, NULL);
	if (error != 0)
		return (error);
	NDFREE_PNBUF(&nd);
	if (nd.ni_vp->v_type != VREG) {
		error = EINVAL;
		goto out;
	}
	error = VOP_GETATTR(nd.ni_vp, &attr, td->td_ucred);
	if (error != 0)
		goto out;
	if (attr.va_size <= 0 || attr.va_size > SOF_FW_BLOB_MAX_SIZE) {
		error = EFBIG;
		goto out;
	}
	buffer = malloc((size_t)attr.va_size, M_DEVBUF, M_WAITOK);
	error = vn_rdwr(UIO_READ, nd.ni_vp, buffer, (int)attr.va_size, 0,
	    UIO_SYSSPACE, IO_NODELOCKED, td->td_ucred, NOCRED, &resid, td);
	if (error == 0 && resid != 0)
		error = EIO;
	if (error == 0) {
		blob->buf = buffer;
		blob->data = buffer;
		blob->size = (size_t)attr.va_size;
		buffer = NULL;
	}
out:
	VOP_UNLOCK(nd.ni_vp);
	(void)vn_close(nd.ni_vp, FREAD, td->td_ucred, td);
	free(buffer, M_DEVBUF);
	return (error);
}

static void
sof_load_blob_task(void *arg, int pending)
{
	struct sof_blob_load_task *load = arg;
	const char *directories[3];
	char intel_dir[64];
	size_t index, count;
	int length;

	length = snprintf(intel_dir, sizeof(intel_dir), "/boot/firmware/intel/%s%s",
	    load->sc->ipc_version == SOF_IPC_V4 ? "sof-ipc4" : "sof",
	    strcmp(load->ext, ".tplg") == 0 ? "-tplg" : "");
	if (length < 0 || (size_t)length >= sizeof(intel_dir)) {
		load->error = ENAMETOOLONG;
		return;
	}
	count = 0;
	directories[count++] = load->sc->ipc_version == SOF_IPC_V4 ?
	    "/boot/firmware/ipc4" : "/boot/firmware/ipc3";
	if (load->sc->ipc_version == SOF_IPC_V3)
		directories[count++] = "/boot/firmware";
	directories[count++] = intel_dir;
	for (index = 0; index < count; index++) {
		length = snprintf(load->path, sizeof(load->path), "%s/%s%s",
		    directories[index], load->name, load->ext);
		if (length < 0 || (size_t)length >= sizeof(load->path)) {
			load->error = ENAMETOOLONG;
			return;
		}
		if (load->sc->ipc_version == SOF_IPC_V4)
			device_printf(load->sc->dev, "IPC4 trying %s\n", load->path);
		else
			SOF_INFO(load->sc, "IPC%u trying %s\n",
			    (unsigned)load->sc->ipc_version, load->path);
		load->error = sof_read_blob_file(load->path, load->blob);
		if (load->error != ENOENT)
			return;
	}
}

static int
sof_load_blob(struct sof_softc *sc, const char *name, const char *ext,
	struct sof_fw_blob *blob)
{
	struct sof_blob_load_task load;
	const char *character;
	int error;

	if (name == NULL || name[0] == '\0' || strstr(name, "..") != NULL)
		return (EINVAL);
	for (character = name; *character != '\0'; character++)
		if (!((*character >= 'a' && *character <= 'z') ||
		    (*character >= 'A' && *character <= 'Z') ||
		    (*character >= '0' && *character <= '9') ||
		    *character == '-' || *character == '_' || *character == '.'))
			return (EINVAL);
	blob->kfw = firmware_get(name);
	if (blob->kfw != NULL) {
		if (blob->kfw->datasize == 0 || blob->kfw->datasize > SOF_FW_BLOB_MAX_SIZE) {
			firmware_put(blob->kfw, FIRMWARE_UNLOAD);
			blob->kfw = NULL;
			return (EFBIG);
		}
		blob->data = blob->kfw->data;
		blob->size = blob->kfw->datasize;
		SOF_INFO(sc, "loaded '%s' from firmware(9) (%zu bytes)\n",
		    name, blob->size);
		return (0);
	}
	if (cold || !root_mounted()) {
		device_printf(sc->dev, "raw firmware '%s' unavailable before filesystem mount\n", name);
		return (EAGAIN);
	}
	memset(&load, 0, sizeof(load));
	load.sc = sc;
	load.name = name;
	load.ext = ext;
	load.blob = blob;
	TASK_INIT(&load.task, 0, sof_load_blob_task, &load);
	error = taskqueue_enqueue(taskqueue_thread, &load.task);
	if (error != 0)
		return (error);
	taskqueue_drain(taskqueue_thread, &load.task);
	if (load.error == 0)
		SOF_INFO(sc, "loaded '%s' from %s (%zu bytes)\n",
		    name, load.path, blob->size);
	return (load.error);
}

static void
sof_release_blob(struct sof_fw_blob *blob)
{
	if (blob->kfw != NULL)
		firmware_put(blob->kfw, FIRMWARE_UNLOAD);
	if (blob->buf != NULL)
		free(blob->buf, M_DEVBUF);
	memset(blob, 0, sizeof(*blob));
}

static void
sof_dmamap_cb(void *arg, bus_dma_segment_t *segs, int nseg, int error)
{
	if (error == 0 && nseg == 1)
		*(bus_addr_t *)arg = segs[0].ds_addr;
}

static int
sof_wait_bits(struct resource *res, bus_size_t off, uint32_t mask,
    uint32_t expected, int timeout_us)
{
	uint32_t val;
	int elapsed;

	for (elapsed = 0; elapsed <= timeout_us; elapsed += SOF_POLL_STEP_US) {
		val = bus_read_4(res, off);
		if (val != UINT32_MAX && (val & mask) == expected)
			return (0);
		DELAY(SOF_POLL_STEP_US);
	}
	return (ETIMEDOUT);
}

static void
sof_clear_d0i3(struct sof_softc *sc)
{
	uint8_t d0i3c;
	int elapsed;

	d0i3c = bus_read_1(sc->hda_res, SOF_HDA_D0I3C);
	if (d0i3c == UINT8_MAX || (d0i3c & SOF_HDA_D0I3C_I3) == 0)
		return;

	for (elapsed = 0; elapsed < SOF_TIMEOUT_SHORT_US;
	    elapsed += SOF_POLL_STEP_US) {
		if ((bus_read_1(sc->hda_res, SOF_HDA_D0I3C) &
		    SOF_HDA_D0I3C_CIP) == 0)
			break;
		DELAY(SOF_POLL_STEP_US);
	}

	bus_write_1(sc->hda_res, SOF_HDA_D0I3C,
	    d0i3c & ~SOF_HDA_D0I3C_I3);

	for (elapsed = 0; elapsed < SOF_TIMEOUT_SHORT_US;
	    elapsed += SOF_POLL_STEP_US) {
		if ((bus_read_1(sc->hda_res, SOF_HDA_D0I3C) &
		    SOF_HDA_D0I3C_CIP) == 0)
			break;
		DELAY(SOF_POLL_STEP_US);
	}
}

static size_t
sof_find_cpd_offset(const uint8_t *data, size_t len)
{
	size_t off, limit;

	limit = MIN(len, SOF_FW_MANIFEST_SCAN_MAX);
	for (off = 0; off + SOF_CPD_MAGIC_LEN <= limit; off += sizeof(uint32_t)) {
		if (memcmp(data + off, SOF_CPD_MAGIC, SOF_CPD_MAGIC_LEN) == 0)
			return (off);
	}
	return (0);
}

static int
sof_dma_alloc(struct sof_softc *sc, size_t fw_payload_len)
{
	size_t fw_region_size;
	int err;

	fw_region_size = roundup2(fw_payload_len, PAGE_SIZE);
	sc->dma_fw_off = 0;
	sc->dma_cap_bdl_off = fw_region_size;
	sc->dma_out_bdl_off = sc->dma_cap_bdl_off + SOF_DMA_BDL_SIZE;
	sc->dma_audio_off = sc->dma_out_bdl_off + SOF_DMA_BDL_SIZE;
	sc->dma_pos_off = sc->dma_audio_off + SOF_DMA_AUDIO_SIZE;
	sc->dma_total_size = sc->dma_audio_off + SOF_DMA_AUDIO_SIZE;

	err = bus_dma_tag_create(
	    bus_get_dma_tag(sc->dev),
	    PAGE_SIZE, 0,
	    BUS_SPACE_MAXADDR,
	    BUS_SPACE_MAXADDR,
	    NULL, NULL,
	    sc->dma_total_size,
	    1,
	    sc->dma_total_size,
	    0, NULL, NULL,
	    &sc->dma_tag);
	if (err != 0)
		return (err);

	err = bus_dmamem_alloc(sc->dma_tag, &sc->dma_kva,
	    BUS_DMA_WAITOK | BUS_DMA_ZERO | BUS_DMA_COHERENT, &sc->dma_map);
	if (err != 0) {
		bus_dma_tag_destroy(sc->dma_tag);
		sc->dma_tag = NULL;
		return (err);
	}

	sc->dma_paddr = 0;
	err = bus_dmamap_load(sc->dma_tag, sc->dma_map, sc->dma_kva,
	    sc->dma_total_size, sof_dmamap_cb, &sc->dma_paddr, BUS_DMA_NOWAIT);
	if (err != 0 || sc->dma_paddr == 0) {
		bus_dmamem_free(sc->dma_tag, sc->dma_kva, sc->dma_map);
		bus_dma_tag_destroy(sc->dma_tag);
		sc->dma_kva = NULL;
		sc->dma_tag = NULL;
		return (err != 0 ? err : ENOMEM);
	}

	SOF_INFO(sc, "allocated %zu KB DMA pool (fw_region=%zu KB, audio_ring=%u KB)\n",
	    sc->dma_total_size / 1024, fw_region_size / 1024,
	    SOF_DMA_AUDIO_SIZE / 1024);
	return (0);
}

static void
sof_dma_free(struct sof_softc *sc)
{
	if (sc->dma_tag != NULL) {
		if (sc->dma_paddr != 0) {
			bus_dmamap_unload(sc->dma_tag, sc->dma_map);
			sc->dma_paddr = 0;
		}
		if (sc->dma_kva != NULL) {
			bus_dmamem_free(sc->dma_tag, sc->dma_kva, sc->dma_map);
			sc->dma_kva = NULL;
		}
		bus_dma_tag_destroy(sc->dma_tag);
		sc->dma_tag = NULL;
	}
}

static void
sof_hda_capture_dma_free(struct sof_softc *sc)
{
	if (sc->hda_cap_dma_tag == NULL)
		return;
	if (sc->hda_cap_dma_loaded)
		bus_dmamap_unload(sc->hda_cap_dma_tag, sc->hda_cap_dma_map);
	if (sc->hda_cap_dma_kva != NULL)
		bus_dmamem_free(sc->hda_cap_dma_tag, sc->hda_cap_dma_kva,
		    sc->hda_cap_dma_map);
	bus_dma_tag_destroy(sc->hda_cap_dma_tag);
	sc->hda_cap_dma_tag = NULL;
	sc->hda_cap_dma_kva = NULL;
	sc->hda_cap_dma_paddr = 0;
	sc->hda_cap_dma_loaded = false;
	sc->rec_hda_buf = NULL;
	sc->rec_hda_phys = 0;
	sc->rec_hda_bdl = NULL;
}

static int
sof_hda_capture_dma_alloc(struct sof_softc *sc)
{
	size_t total_size;
	unsigned int index;
	int err;

	total_size = SOF_DMA_BDL_SIZE + SOF_DMA_AUDIO_SIZE;
	err = bus_dma_tag_create(bus_get_dma_tag(sc->dev), PAGE_SIZE, 0,
	    BUS_SPACE_MAXADDR_32BIT, BUS_SPACE_MAXADDR, NULL, NULL,
	    total_size, 1, total_size, 0, NULL, NULL, &sc->hda_cap_dma_tag);
	if (err != 0)
		return (err);
	err = bus_dmamem_alloc(sc->hda_cap_dma_tag, &sc->hda_cap_dma_kva,
	    BUS_DMA_WAITOK | BUS_DMA_ZERO | BUS_DMA_COHERENT,
	    &sc->hda_cap_dma_map);
	if (err != 0)
		goto fail;
	err = bus_dmamap_load(sc->hda_cap_dma_tag, sc->hda_cap_dma_map,
	    sc->hda_cap_dma_kva, total_size, sof_dmamap_cb,
	    &sc->hda_cap_dma_paddr, BUS_DMA_NOWAIT);
	if (err != 0)
		goto fail;
	sc->hda_cap_dma_loaded = true;
	if (sc->hda_cap_dma_paddr == 0) {
		err = ENOMEM;
		goto fail;
	}
	sc->rec_hda_buf = (uint8_t *)sc->hda_cap_dma_kva + SOF_DMA_BDL_SIZE;
	sc->rec_hda_phys = sc->hda_cap_dma_paddr + SOF_DMA_BDL_SIZE;
	sc->rec_hda_bdl = (struct sof_bdl_entry *)
	    ((uint8_t *)sc->hda_cap_dma_kva + 1024);
	for (index = 0; index < SOF_HDA_BDL_PERIODS; index++) {
		sc->rec_hda_bdl[index].addr = htole64(sc->rec_hda_phys +
		    index * PAGE_SIZE);
		sc->rec_hda_bdl[index].len = htole32(PAGE_SIZE);
		sc->rec_hda_bdl[index].ioc = htole32(1);
	}
	bus_dmamap_sync(sc->hda_cap_dma_tag, sc->hda_cap_dma_map,
	    BUS_DMASYNC_PREREAD | BUS_DMASYNC_PREWRITE);
	SOF_DBG(sc, "HDA capture DMA allocated: ring=%u bytes BDL=%u entries\n",
	    SOF_DMA_AUDIO_SIZE, SOF_HDA_BDL_PERIODS);
	return (0);
fail:
	sof_hda_capture_dma_free(sc);
	return (err);
}

static void
sof_playback_dma_free(struct sof_softc *sc)
{
	if (sc->play_dma_tag == NULL)
		return;
	if (sc->play_dma_loaded)
		bus_dmamap_unload(sc->play_dma_tag, sc->play_dma_map);
	if (sc->play_dma_kva != NULL)
		bus_dmamem_free(sc->play_dma_tag, sc->play_dma_kva,
		    sc->play_dma_map);
	bus_dma_tag_destroy(sc->play_dma_tag);
	sc->play_dma_tag = NULL;
	sc->play_dma_kva = NULL;
	sc->play_dma_paddr = 0;
	sc->play_dma_loaded = false;
}

static int
sof_playback_dma_alloc(struct sof_softc *sc)
{
	int err;

	err = bus_dma_tag_create(bus_get_dma_tag(sc->dev), PAGE_SIZE, 0,
	    BUS_SPACE_MAXADDR_32BIT, BUS_SPACE_MAXADDR, NULL, NULL,
	    SOF_PLAYBACK_DMA_SIZE, 1, SOF_PLAYBACK_DMA_SIZE, 0, NULL, NULL,
	    &sc->play_dma_tag);
	if (err != 0)
		return (err);
	err = bus_dmamem_alloc(sc->play_dma_tag, &sc->play_dma_kva,
	    BUS_DMA_WAITOK | BUS_DMA_ZERO | BUS_DMA_COHERENT, &sc->play_dma_map);
	if (err != 0)
		goto fail;
	err = bus_dmamap_load(sc->play_dma_tag, sc->play_dma_map,
	    sc->play_dma_kva, SOF_PLAYBACK_DMA_SIZE, sof_dmamap_cb,
	    &sc->play_dma_paddr, BUS_DMA_NOWAIT);
	if (err != 0)
		goto fail;
	sc->play_dma_loaded = true;
	if (sc->play_dma_paddr == 0) {
		err = ENOMEM;
		goto fail;
	}
	return (0);
fail:
	sof_playback_dma_free(sc);
	return (err);
}

static int
sof_hda_reset(struct sof_softc *sc)
{
	uint32_t gctl;
	int err;

	gctl = sof_hda_read4(sc, SOF_HDA_GCTL);
	sof_hda_write4(sc, SOF_HDA_GCTL, gctl & ~SOF_HDA_GCTL_CRST);
	err = sof_wait_bits(sc->hda_res, SOF_HDA_GCTL, SOF_HDA_GCTL_CRST, 0,
	    SOF_TIMEOUT_SHORT_US);
	if (err != 0)
		return (err);

	DELAY(SOF_HDA_CRST_SETTLE_US);
	gctl = sof_hda_read4(sc, SOF_HDA_GCTL);
	sof_hda_write4(sc, SOF_HDA_GCTL, gctl | SOF_HDA_GCTL_CRST);
	err = sof_wait_bits(sc->hda_res, SOF_HDA_GCTL, SOF_HDA_GCTL_CRST,
	    SOF_HDA_GCTL_CRST, SOF_TIMEOUT_SHORT_US);
	if (err != 0)
		return (err);

	DELAY(SOF_HDA_CRST_SETTLE_US);
	return (0);
}

static int
sof_setup_bdl_stream(struct sof_softc *sc, bus_size_t sd_base,
    bus_size_t data_off, uint32_t len, bus_size_t bdl_off, uint8_t tag)
{
	struct sof_bdl_entry *bdl;
	uint64_t bdl_paddr;
	uint32_t ctl;
	uint16_t fmt;
	int err;

	ctl = sof_hda_read4(sc, sd_base + SOF_HDA_SD_CTL);
	sof_hda_write4(sc, sd_base + SOF_HDA_SD_CTL,
	    (ctl & ~SOF_HDA_SD_CTL_RUN) | SOF_HDA_SD_CTL_RST);
	err = sof_wait_bits(sc->hda_res, sd_base + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, SOF_HDA_SD_CTL_RST, SOF_TIMEOUT_SHORT_US);
	if (err != 0)
		return (err);

	sof_hda_write4(sc, sd_base + SOF_HDA_SD_CTL, ctl & ~SOF_HDA_SD_CTL_RST);
	err = sof_wait_bits(sc->hda_res, sd_base + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, 0, SOF_TIMEOUT_SHORT_US);
	if (err != 0)
		return (err);

	bus_write_1(sc->hda_res, sd_base + SOF_HDA_SD_STS, SOF_HDA_SD_STS_MASK);

	bdl = (struct sof_bdl_entry *)((uint8_t *)sc->dma_kva + bdl_off);
	bdl[0].addr = htole64((uint64_t)(sc->dma_paddr + data_off));
	bdl[0].len = htole32(len);
	bdl[0].ioc = htole32(0);

	fmt = SOF_HDA_FMT_BASE_48KHZ | SOF_HDA_FMT_BITS_24 |
	    SOF_HDA_FMT_CHAN(SOF_DEFAULT_CHANNELS);
	bdl_paddr = (uint64_t)(sc->dma_paddr + bdl_off);
	sof_hda_write4(sc, sd_base + SOF_HDA_SD_CBL, len);
	bus_write_2(sc->hda_res, sd_base + SOF_HDA_SD_LVI, 0);
	bus_write_2(sc->hda_res, sd_base + SOF_HDA_SD_FMT, fmt);
	sof_hda_write4(sc, sd_base + SOF_HDA_SD_BDLPL,
	    (uint32_t)(bdl_paddr & UINT32_MAX));
	sof_hda_write4(sc, sd_base + SOF_HDA_SD_BDLPU,
	    (uint32_t)(bdl_paddr >> 32));

	ctl = sof_hda_read4(sc, sd_base + SOF_HDA_SD_CTL);
	ctl = (ctl & SOF_HDA_SD_TAG_MASK) |
	    ((uint32_t)(tag & 0x0fU) << SOF_HDA_SD_TAG_SHIFT);
	sof_hda_write4(sc, sd_base + SOF_HDA_SD_CTL, ctl);

	return (0);
}

static void
sof_stop_stream(struct sof_softc *sc, bus_size_t sd_base)
{
	uint32_t ctl;
	uint8_t ctl0;

	ctl = sof_hda_read4(sc, sd_base + SOF_HDA_SD_CTL);
	sof_hda_write4(sc, sd_base + SOF_HDA_SD_CTL,
	    ctl & ~(SOF_HDA_SD_CTL_RUN | SOF_HDA_SD_CTL_IOCE |
	    SOF_HDA_SD_CTL_FEIE | SOF_HDA_SD_CTL_DEIE));
	(void)sof_wait_bits(sc->hda_res, sd_base + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RUN, 0, SOF_TIMEOUT_SHORT_US);
	bus_write_1(sc->hda_res, sd_base + SOF_HDA_SD_STS, SOF_HDA_SD_STS_MASK);
	ctl0 = bus_read_1(sc->hda_res, sd_base + SOF_HDA_SD_CTL);
	bus_write_1(sc->hda_res, sd_base + SOF_HDA_SD_CTL,
	    ctl0 | SOF_HDA_SD_CTL_RST);
	if (sof_wait_bits(sc->hda_res, sd_base + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, SOF_HDA_SD_CTL_RST, SOF_TIMEOUT_SHORT_US) != 0)
		device_printf(sc->dev, "timeout asserting stream reset at 0x%zx\n",
		    sd_base);
	bus_write_1(sc->hda_res, sd_base + SOF_HDA_SD_CTL,
	    ctl0 & ~SOF_HDA_SD_CTL_RST);
	if (sof_wait_bits(sc->hda_res, sd_base + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, 0, SOF_TIMEOUT_SHORT_US) != 0)
		device_printf(sc->dev, "timeout clearing stream reset at 0x%zx\n",
		    sd_base);
	bus_write_1(sc->hda_res, sd_base + SOF_HDA_SD_STS, SOF_HDA_SD_STS_MASK);
}

static bool
sof_is_fw_ready_at(struct sof_softc *sc, bus_size_t off)
{
	uint32_t sz, cmd;

	sz = sof_dsp_read4(sc, off);
	cmd = sof_dsp_read4(sc, off + sizeof(uint32_t));
	return (sz >= SOF_IPC_FW_READY_SIZE && sz <= SOF_FW_READY_MAX_SIZE &&
	    cmd == SOF_IPC_FW_READY);
}

static bus_size_t
sof_locate_fw_ready(struct sof_softc *sc)
{
	bus_size_t off, bar4_len;

	bar4_len = rman_get_size(sc->dsp_res);

	if (sc->chip->boot_outbox_hint + SOF_IPC_FW_READY_SIZE <= bar4_len &&
	    sof_is_fw_ready_at(sc, sc->chip->boot_outbox_hint))
		return (sc->chip->boot_outbox_hint);

	for (off = sc->chip->sram_win_start;
	    off <= sc->chip->sram_win_end &&
	    off + SOF_IPC_FW_READY_SIZE <= bar4_len;
	    off += PAGE_SIZE) {
		if (sof_is_fw_ready_at(sc, off))
			return (off);
	}

	return (0);
}

static int
sof_boot_cavs_dsp(struct sof_softc *sc, size_t cpd_off, size_t payload_len)
{
	uint32_t pgctl, cgctl, em2, v, abi, rom_ipc;
	uint16_t ver_maj, ver_min, ver_mic, ver_bld;
	bus_size_t outbox, bar4_len;
	uint8_t ltrp;
	int err;

	sof_clear_d0i3(sc);

	pgctl = pci_read_config(sc->dev, SOF_PCI_PGCTL, sizeof(uint32_t));
	cgctl = pci_read_config(sc->dev, SOF_PCI_CGCTL, sizeof(uint32_t));
	em2 = sof_hda_read4(sc, SOF_HDA_EM2);
	ltrp = bus_read_1(sc->hda_res, SOF_HDA_LTRP);

	pci_write_config(sc->dev, SOF_PCI_PGCTL,
	    pgctl | SOF_PCI_PGCTL_LSRMD_DIS, sizeof(uint32_t));
	if (cgctl != UINT32_MAX) {
		pci_write_config(sc->dev, SOF_PCI_CGCTL,
		    cgctl & ~SOF_PCI_CGCTL_MISCBDCGE_DIS, sizeof(uint32_t));
	}
	sof_hda_write4(sc, SOF_HDA_EM2, em2 & ~SOF_HDA_EM2_LFLPU);
	bus_write_1(sc->hda_res, SOF_HDA_LTRP,
	    (ltrp & ~SOF_HDA_LTRP_MASK) |
	    (SOF_HDA_LTRP_ACTIVE_NS & SOF_HDA_LTRP_MASK));

	err = sof_hda_reset(sc);
	if (err != 0) {
		device_printf(sc->dev, "boot failed at hda-reset: %d\n", err);
		return (err);
	}

	sof_clear_d0i3(sc);
	sof_hda_write4(sc, SOF_HDA_PPCTL, SOF_HDA_PPCTL_GPROCEN);
	if ((sof_hda_read4(sc, SOF_HDA_PPCTL) & SOF_HDA_PPCTL_GPROCEN) == 0) {
		device_printf(sc->dev, "boot failed: PPCTL.GPROCEN stuck\n");
		return (EIO);
	}

	sof_hda_write4(sc, SOF_HDA_PPCTL, SOF_HDA_PPCTL_GPROCEN |
	    SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD0_IDX) |
	    SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD7_IDX));

	memcpy((uint8_t *)sc->dma_kva + sc->dma_fw_off,
	    (const uint8_t *)sc->fw_blob.data + cpd_off, payload_len);

	err = sof_setup_bdl_stream(sc, SOF_HDA_SD0_BASE, sc->dma_audio_off,
	    PAGE_SIZE, sc->dma_cap_bdl_off, SOF_CAPTURE_STREAM_TAG);
	if (err != 0) {
		device_printf(sc->dev, "boot failed at SD0 setup: %d\n", err);
		return (err);
	}

	err = sof_setup_bdl_stream(sc, SOF_HDA_SD7_BASE, sc->dma_fw_off,
	    (uint32_t)payload_len, sc->dma_out_bdl_off, SOF_ROM_LOADER_TAG);
	if (err != 0) {
		device_printf(sc->dev, "boot failed at SD7 setup: %d\n", err);
		return (err);
	}

	sof_hda_write4(sc, SOF_HDA_SPIB(SOF_HDA_SD7_IDX),
	    (uint32_t)payload_len);
	sof_hda_write4(sc, SOF_HDA_SPIBCTL,
	    SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD7_IDX));
	bus_dmamap_sync(sc->dma_tag, sc->dma_map,
	    BUS_DMASYNC_PREREAD | BUS_DMASYNC_PREWRITE);

	v = sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CTL);
	sof_hda_write4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CTL,
	    v | SOF_HDA_SD_CTL_RUN);

	v = sof_dsp_read4(sc, SOF_DSP_ADSPCS);
	if (sc->ipc_version == SOF_IPC_V4)
		sc->ipc4_core_powered = true;
	sof_dsp_write4(sc, SOF_DSP_ADSPCS,
	    v | SOF_DSP_ADSPCS_SPA(0) | SOF_DSP_ADSPCS_CSTALL(0) |
	    SOF_DSP_ADSPCS_CRST(0));
	err = sof_wait_bits(sc->dsp_res, SOF_DSP_ADSPCS,
	    SOF_DSP_ADSPCS_CPA(0), SOF_DSP_ADSPCS_CPA(0),
	    SOF_TIMEOUT_SHORT_US);
	if (err != 0) {
		device_printf(sc->dev, "boot failed at core0 power-up: %d\n",
		    err);
		goto stop_streams;
	}

	rom_ipc = SOF_ROM_IPC_LOAD_FW |
	    (SOF_ROM_LOADER_TAG << SOF_ROM_IPC_TAG_SHIFT);
	sof_dsp_write4(sc, SOF_DSP_HIPCIDA, SOF_DSP_IPC_DONE);
	sof_dsp_write4(sc, SOF_DSP_HIPCIDR, rom_ipc);

	v = sof_dsp_read4(sc, SOF_DSP_ADSPCS);
	sof_dsp_write4(sc, SOF_DSP_ADSPCS, v & ~SOF_DSP_ADSPCS_CRST(0));
	err = sof_wait_bits(sc->dsp_res, SOF_DSP_ADSPCS,
	    SOF_DSP_ADSPCS_CRST(0), 0, SOF_TIMEOUT_SHORT_US);
	if (err != 0) {
		device_printf(sc->dev, "boot failed at core0 unreset: %d\n",
		    err);
		goto stop_streams;
	}

	v = sof_dsp_read4(sc, SOF_DSP_ADSPCS);
	sof_dsp_write4(sc, SOF_DSP_ADSPCS, v & ~SOF_DSP_ADSPCS_CSTALL(0));

	err = sof_wait_bits(sc->dsp_res, SOF_DSP_HIPCIDA,
	    SOF_DSP_IPC_DONE, SOF_DSP_IPC_DONE, SOF_TIMEOUT_IPC_ACK_US);
	if (err != 0) {
		device_printf(sc->dev,
		    "boot failed waiting for ROM IPC ack (ROM_STATUS=0x%08x)\n",
		    sof_dsp_read4(sc, SOF_DSP_ROM_STATUS));
		goto stop_streams;
	}
	sof_dsp_write4(sc, SOF_DSP_HIPCIDA, SOF_DSP_IPC_DONE);

	err = sof_wait_bits(sc->dsp_res, SOF_DSP_ROM_STATUS,
	    SOF_ROM_STATUS_MASK, SOF_ROM_STATUS_READY,
	    SOF_TIMEOUT_ROM_READY_US);
	if (err != 0) {
		device_printf(sc->dev,
		    "boot failed waiting for ROM ready (ROM_STATUS=0x%08x)\n",
		    sof_dsp_read4(sc, SOF_DSP_ROM_STATUS));
		goto stop_streams;
	}

	v = sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    v | SOF_HDA_SD_CTL_RUN);

	err = sof_wait_bits(sc->dsp_res, SOF_DSP_ROM_STATUS,
	    SOF_ROM_STATUS_MASK, SOF_ROM_STATUS_FW_ENTERED,
	    SOF_TIMEOUT_FW_XFER_US);
	if (err != 0) {
		device_printf(sc->dev,
		    "boot failed during FW transfer (ROM_STATUS=0x%08x)\n",
		    sof_dsp_read4(sc, SOF_DSP_ROM_STATUS));
		goto stop_streams;
	}

	sof_stop_stream(sc, SOF_HDA_SD7_BASE);
	sof_stop_stream(sc, SOF_HDA_SD0_BASE);
	sof_hda_write4(sc, SOF_HDA_SPIBCTL, 0);

	if (sc->ipc_version == SOF_IPC_V4) {
		sc->ipc_inbox_off = 0xa0000;
		sc->ipc_outbox_off = 0x81000;
		atomic_store_rel_int(&sc->ipc4_irq_armed, 1);
		sof_hda_write4(sc, SOF_HDA_PPCTL,
		    sof_hda_read4(sc, SOF_HDA_PPCTL) | (1U << 31));
		sof_hda_write4(sc, SOF_HDA_INTCTL,
		    sof_hda_read4(sc, SOF_HDA_INTCTL) | SOF_HDA_INTCTL_GIE);
		sof_dsp_write4(sc, SOF_IPC4_HIPCCTL,
		    sof_dsp_read4(sc, SOF_IPC4_HIPCCTL) | SOF_IPC4_IRQ_BITS);
		sof_dsp_write4(sc, SOF_IPC4_ADSPIC,
		    sof_dsp_read4(sc, SOF_IPC4_ADSPIC) | 1U);
		err = sof_ipc4_wait_ready(sc);
		if (err != 0) {
			device_printf(sc->dev, "IPC4 FW_READY timed out or failed: %d\n", err);
			return (err);
		}
		device_printf(sc->dev, "IPC4 FW_READY received\n");
		return (0);
	}

	err = sof_wait_bits(sc->dsp_res, SOF_DSP_HIPCTDR,
	    SOF_DSP_IPC_BUSY, SOF_DSP_IPC_BUSY, SOF_TIMEOUT_FW_READY_US);
	if (err != 0) {
		device_printf(sc->dev, "timed out waiting for FW_READY\n");
		return (err);
	}

	outbox = sof_locate_fw_ready(sc);
	if (outbox == 0) {
		device_printf(sc->dev,
		    "FW_READY signature not found in BAR4 SRAM (0x%zx..0x%zx)\n",
		    sc->chip->sram_win_start, sc->chip->sram_win_end);
		return (EPROTO);
	}

	bar4_len = rman_get_size(sc->dsp_res);
	ver_maj = bus_read_2(sc->dsp_res, outbox + SOF_FW_READY_VER_OFF);
	ver_min = bus_read_2(sc->dsp_res, outbox + SOF_FW_READY_VER_OFF + 2);
	ver_mic = bus_read_2(sc->dsp_res, outbox + SOF_FW_READY_VER_OFF + 4);
	ver_bld = bus_read_2(sc->dsp_res, outbox + SOF_FW_READY_VER_OFF + 6);
	abi = sof_dsp_read4(sc, outbox + SOF_FW_READY_ABI_OFF);
	sc->ipc_inbox_off = sof_dsp_read4(sc, outbox + SOF_FW_READY_INBOX_OFF);
	sc->ipc_debug_off = sof_dsp_read4(sc, outbox + SOF_FW_READY_DEBUG_OFF);
	if (sc->ipc_inbox_off < sc->chip->sram_win_start ||
	    sc->ipc_inbox_off >= bar4_len)
		sc->ipc_inbox_off = SOF_CAVS25_INBOX_FALLBACK;
	if (sc->ipc_debug_off < sc->chip->sram_win_start ||
	    sc->ipc_debug_off >= bar4_len)
		sc->ipc_debug_off = sc->chip->sram_win_end;
	sc->ipc_outbox_off = (uint32_t)outbox;

	sof_dsp_write4(sc, SOF_DSP_HIPCTDR, SOF_DSP_IPC_BUSY);
	sof_dsp_write4(sc, SOF_DSP_HIPCTDA, SOF_DSP_IPC_DONE);

	if ((abi >> SOF_IPC_ABI_MAJOR_SHIFT) != SOF_IPC_ABI_MAJOR_V3) {
		device_printf(sc->dev,
		    "unsupported SOF ABI=0x%08x at outbox=0x%zx\n",
		    abi, outbox);
		return (EPROTO);
	}

	device_printf(sc->dev,
	    "SOF FW_READY at 0x%zx! fw=%u.%u.%u-%u ABI=0x%08x dsp_box=0x%x host_box=0x%x stream_box=0x%x debug_box=0x%x\n",
	    outbox, ver_maj, ver_min, ver_mic, ver_bld, abi,
	    sof_dsp_read4(sc, outbox + 72),
	    sof_dsp_read4(sc, outbox + 80),
	    sof_dsp_read4(sc, outbox + 88),
	    sof_dsp_read4(sc, outbox + 96));


	return (0);

stop_streams:
	sof_stop_stream(sc, SOF_HDA_SD7_BASE);
	sof_stop_stream(sc, SOF_HDA_SD0_BASE);
	sof_hda_write4(sc, SOF_HDA_SPIBCTL, 0);
	return (err);
}

static void
sof_build_compressed_page_table(uint8_t *pt_kva, bus_addr_t audio_paddr,
    uint32_t pages)
{
	uint32_t i, pfn0, pfn1;
	uint8_t *dst = pt_kva;

	for (i = 0; i < pages; i += 2) {
		pfn0 = (uint32_t)((audio_paddr + (bus_addr_t)i * PAGE_SIZE) >>
		    PAGE_SHIFT);
		pfn1 = (i + 1 < pages) ?
		    (uint32_t)((audio_paddr +
		    (bus_addr_t)(i + 1) * PAGE_SIZE) >> PAGE_SHIFT) : 0;

		dst[0] = (uint8_t)(pfn0 & 0xffU);
		dst[1] = (uint8_t)((pfn0 >> 8) & 0xffU);
		dst[2] = (uint8_t)(((pfn0 >> 16) & 0x0fU) |
		    ((pfn1 & 0x0fU) << 4));
		dst[3] = (uint8_t)((pfn1 >> 4) & 0xffU);
		dst[4] = (uint8_t)((pfn1 >> 12) & 0xffU);
		dst += 5;
	}
}

void
sof_dsp_hda_capture_stop(struct sof_softc *sc)
{
	struct sof_ipc_stream msg;
	struct sof_ipc_reply reply;
	uint32_t ctl;
	int error;

	sc->hda_cap_ready = false;
	if (sc->hda_cap_link_off != 0) {
		ctl = sof_hda_read4(sc, sc->hda_cap_link_off);
		sof_hda_write4(sc, sc->hda_cap_link_off,
		    ctl & ~(SOF_HDA_SD_CTL_RUN | SOF_HDA_SD_CTL_RST));
	}
	if (sc->hda_cap_host_claimed)
		sof_stop_stream(sc, SOF_HDA_SD1_BASE);
	memset(&msg, 0, sizeof(msg));
	msg.hdr.size = sizeof(msg);
	msg.comp_id = sc->hda_cap_host_comp_id;
	if (sc->hda_cap_streaming) {
		msg.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_TRIG_STOP;
		error = sof_ipc_tx(sc, &msg, sizeof(msg), &reply, sizeof(reply));
		if (error != 0)
			device_printf(sc->dev, "HDA capture TRIG_STOP failed: %d\n", error);
		sc->hda_cap_streaming = false;
	}
	if (sc->hda_cap_pcm_prepared) {
		msg.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_PCM_FREE;
		error = sof_ipc_tx(sc, &msg, sizeof(msg), &reply, sizeof(reply));
		if (error != 0)
			device_printf(sc->dev, "HDA capture PCM_FREE failed: %d\n", error);
		sc->hda_cap_pcm_prepared = false;
	}
	if (sc->hda_cap_host_claimed) {
		ctl = sof_hda_read4(sc, SOF_HDA_PPCTL);
		if (!sc->hda_cap_pp_was_set)
			ctl &= ~(1U << 1);
		if (!sc->hda_cap_link_pp_was_set)
			ctl &= ~(1U << SOF_HDA_CAPTURE_LINK_INDEX);
		sof_hda_write4(sc, SOF_HDA_PPCTL, ctl);
	}
	sc->hda_cap_host_claimed = false;
	sc->hda_cap_link_off = 0;
}

int
sof_dsp_hda_capture_start(struct sof_softc *sc)
{
	struct sof_ipc_pcm_params pcm;
	struct sof_ipc_pcm_params_reply pcm_reply;
	struct sof_ipc_stream trig;
	struct sof_ipc_reply reply;
	bus_size_t pp, link, bar_size;
	uint64_t bdl_paddr;
	uint32_t gcap, streams, inputs, ctl, ppctl, first, second;
	const char *stage;
	unsigned int index;
	int error;

	if (sc->rec_hda_buf == NULL || sc->hda_cap_host_comp_id == 0)
		return (ENOENT);
	bar_size = rman_get_size(sc->hda_res);
	pp = SOF_HDA_PPCTL - 4;
	gcap = sof_hda_read4(sc, SOF_HDA_GCAP);
	inputs = (gcap >> 8) & 0x0f;
	streams = inputs + ((gcap >> 12) & 0x0f);
	link = pp + 0x10 + 0x10 * streams + 0x10 * SOF_HDA_CAPTURE_LINK_INDEX;
	if (gcap == UINT32_MAX || inputs <= SOF_HDA_CAPTURE_LINK_INDEX ||
	    link + 0x10 > bar_size ||
	    ((sof_hda_read4(sc, pp) >> 16) & 0x0fff) != 3)
		return (ENXIO);
	ctl = sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL);
	if (ctl == UINT32_MAX || (ctl & SOF_HDA_SD_CTL_RUN) != 0 ||
	    (sof_hda_read4(sc, link) & SOF_HDA_SD_CTL_RUN) != 0)
		return (EBUSY);
	ppctl = sof_hda_read4(sc, SOF_HDA_PPCTL);
	sc->hda_cap_pp_was_set = (ppctl & (1U << 1)) != 0;
	sc->hda_cap_link_pp_was_set =
	    (ppctl & (1U << SOF_HDA_CAPTURE_LINK_INDEX)) != 0;
	sc->hda_cap_host_claimed = true;
	sc->hda_cap_link_off = link;
	sof_hda_write4(sc, SOF_HDA_PPCTL, ppctl | SOF_HDA_PPCTL_GPROCEN |
	    (1U << 1) | (1U << SOF_HDA_CAPTURE_LINK_INDEX));
	stage = "SD1 reset assert";
	sof_hda_write4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL, SOF_HDA_SD_CTL_RST);
	error = sof_wait_bits(sc->hda_res, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, SOF_HDA_SD_CTL_RST, SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		goto fail;
	sof_hda_write4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL, 0);
	stage = "SD1 reset release";
	error = sof_wait_bits(sc->hda_res, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, 0, SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		goto fail;
	bus_write_1(sc->hda_res, SOF_HDA_SD1_BASE + SOF_HDA_SD_STS,
	    SOF_HDA_SD_STS_MASK);
	sof_hda_write4(sc, SOF_HDA_SPIBCTL,
	    sof_hda_read4(sc, SOF_HDA_SPIBCTL) & ~(1U << 1));
	ctl = sof_hda_read4(sc, link);
	stage = "PPLC reset assert";
	sof_hda_write4(sc, link, ctl | SOF_HDA_SD_CTL_RST);
	error = sof_wait_bits(sc->hda_res, link, SOF_HDA_SD_CTL_RST,
	    SOF_HDA_SD_CTL_RST, SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		goto fail;
	sof_hda_write4(sc, link, ctl & ~(SOF_HDA_SD_CTL_RST | SOF_HDA_SD_CTL_RUN));
	stage = "PPLC reset release";
	error = sof_wait_bits(sc->hda_res, link, SOF_HDA_SD_CTL_RST, 0,
	    SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		goto fail;
	sof_hda_write4(sc, link, SOF_HDA_CAPTURE_STREAM_TAG << SOF_HDA_SD_TAG_SHIFT);
	bus_write_2(sc->hda_res, link + 4, SOF_HDA_FMT_BITS_24 | SOF_HDA_FMT_CHAN(2));
	memset(sc->hda_cap_dma_kva, 0, 1024);
	sof_build_compressed_page_table(sc->hda_cap_dma_kva, sc->rec_hda_phys,
	    SOF_HDA_BDL_PERIODS);
	bdl_paddr = sc->hda_cap_dma_paddr + 1024;
	sof_hda_write4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_CAPTURE_HOST_TAG << SOF_HDA_SD_TAG_SHIFT);
	sof_hda_write4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_CBL, SOF_DMA_AUDIO_SIZE);
	bus_write_2(sc->hda_res, SOF_HDA_SD1_BASE + SOF_HDA_SD_LVI,
	    SOF_HDA_BDL_PERIODS - 1);
	bus_write_2(sc->hda_res, SOF_HDA_SD1_BASE + SOF_HDA_SD_FMT,
	    SOF_HDA_FMT_BITS_32 | SOF_HDA_FMT_CHAN(2));
	sof_hda_write4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_BDLPL, (uint32_t)bdl_paddr);
	sof_hda_write4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_BDLPU, (uint32_t)(bdl_paddr >> 32));
	bus_dmamap_sync(sc->hda_cap_dma_tag, sc->hda_cap_dma_map,
	    BUS_DMASYNC_PREREAD | BUS_DMASYNC_PREWRITE);
	memset(&pcm, 0, sizeof(pcm));
	memset(&pcm_reply, 0, sizeof(pcm_reply));
	pcm.hdr.size = sizeof(pcm);
	pcm.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_PCM_PARAMS;
	pcm.comp_id = sc->hda_cap_host_comp_id;
	pcm.flags = SOF_PCM_FLAG_XRUN_STOP;
	pcm.params.hdr.size = sizeof(pcm.params);
	pcm.params.buffer.hdr.size = sizeof(pcm.params.buffer);
	pcm.params.buffer.phy_addr = (uint32_t)sc->hda_cap_dma_paddr;
	pcm.params.buffer.pages = SOF_HDA_BDL_PERIODS;
	pcm.params.buffer.size = SOF_DMA_AUDIO_SIZE;
	pcm.params.direction = SOF_IPC_STREAM_CAPTURE;
	pcm.params.frame_fmt = SOF_IPC_FRAME_S32_LE;
	pcm.params.buffer_fmt = SOF_IPC_BUFFER_INTERLEAVED;
	pcm.params.rate = SOF_DEFAULT_SAMPLE_RATE;
	pcm.params.stream_tag = SOF_HDA_CAPTURE_HOST_TAG;
	pcm.params.channels = 2;
	pcm.params.sample_valid_bytes = 4;
	pcm.params.sample_container_bytes = 4;
	pcm.params.host_period_bytes = PAGE_SIZE;
	for (index = 0; index < 2; index++)
		pcm.params.chmap[index] = index;
	stage = "PCM_PARAMS";
	error = sof_ipc_tx(sc, &pcm, sizeof(pcm), &pcm_reply, sizeof(pcm_reply));
	if (error != 0)
		goto fail;
	sc->hda_cap_pcm_prepared = true;
	sc->hda_cap_posn_off = pcm_reply.posn_offset;
	SOF_DBG(sc, "HDA capture PCM_PARAMS host=%u tag=%u reply_err=%d\n",
	    pcm.comp_id, pcm.params.stream_tag, pcm_reply.rhdr.error);
	sof_hda_write4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL,
	    (SOF_HDA_CAPTURE_HOST_TAG << SOF_HDA_SD_TAG_SHIFT) | SOF_HDA_SD_CTL_RUN);
	stage = "SD1 RUN";
	error = sof_wait_bits(sc->hda_res, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RUN, SOF_HDA_SD_CTL_RUN, SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		goto fail;
	memset(&trig, 0, sizeof(trig));
	trig.hdr.size = sizeof(trig);
	trig.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_TRIG_START;
	trig.comp_id = sc->hda_cap_host_comp_id;
	stage = "TRIG_START";
	error = sof_ipc_tx(sc, &trig, sizeof(trig), &reply, sizeof(reply));
	if (error != 0)
		goto fail;
	sc->hda_cap_streaming = true;
	SOF_DBG(sc, "HDA capture TRIG_START host=%u reply_err=%d\n",
	    trig.comp_id, reply.error);
	sof_hda_write4(sc, link,
	    (SOF_HDA_CAPTURE_STREAM_TAG << SOF_HDA_SD_TAG_SHIFT) | SOF_HDA_SD_CTL_RUN);
	stage = "PPLC RUN";
	error = sof_wait_bits(sc->hda_res, link, SOF_HDA_SD_CTL_RUN,
	    SOF_HDA_SD_CTL_RUN, SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		goto fail;
	first = sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_LPIB);
	DELAY(10000);
	second = sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_LPIB);
	SOF_INFO(sc, "HDA capture SD1 LPIB=%u->%u PPLC=0x%zx CTL=0x%08x\n",
	    first, second, link, sof_hda_read4(sc, link));
	sc->hda_cap_ready = true;
	return (0);
fail:
	device_printf(sc->dev,
	    "HDA capture %s failed: %d SD1_CTL=0x%08x PPLC=0x%zx CTL=0x%08x PPCTL=0x%08x\n",
	    stage, error, sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL),
	    link, sof_hda_read4(sc, link), sof_hda_read4(sc, SOF_HDA_PPCTL));
	sof_dsp_hda_capture_stop(sc);
	return (error);
}

void
sof_dsp_hda_capture_diagnostic(struct sof_softc *sc)
{
	uint32_t first, second, link_first, link_second;
	unsigned int attempt;

	if (!sc->hda_cap_ready)
		return;
	first = sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_LPIB);
	link_first = sof_hda_read4(sc, sc->hda_cap_link_off + 8);
	second = first;
	for (attempt = 0; attempt < 10 && second == first; attempt++) {
		DELAY(10000);
		second = sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_LPIB);
	}
	link_second = sof_hda_read4(sc, sc->hda_cap_link_off + 8);
	SOF_INFO(sc, "HDA capture after codec: SD1 LPIB=%u->%u CTL=0x%08x PPLC LLP=%u->%u CTL=0x%08x\n",
	    first, second, sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL),
	    link_first, link_second, sof_hda_read4(sc, sc->hda_cap_link_off));
	if (first == UINT32_MAX || second == UINT32_MAX || second == first) {
		device_printf(sc->dev, "HDA capture SD1 did not advance; disabling optional pipeline\n");
		sof_dsp_hda_capture_stop(sc);
		sc->ipc_ops->tplg_fini(sc);
	}
}

static int
sof_start_cyclic_capture(struct sof_softc *sc)
{
	struct sof_bdl_entry *bdl;
	struct sof_ipc_pcm_params pcm;
	struct sof_ipc_pcm_params_reply pcm_rep;
	struct sof_ipc_stream trig;
	uint8_t reply[SOF_IPC_MSG_MAX_SIZE];
	bus_size_t hda_bdl_off;
	uint64_t bdl_paddr;
	uint32_t ctl, ppctl, i, pages, period_bytes, sample_bytes, frame_fmt, em2;
	uint16_t fmt;
	int err;

	sample_bytes = sc->dmic_fifo_bits / SOF_BITS_PER_BYTE;
	frame_fmt = (sc->dmic_fifo_bits == 32) ?
	    SOF_IPC_FRAME_S32_LE : SOF_IPC_FRAME_S16_LE;
	period_bytes = PAGE_SIZE;
	pages = howmany(SOF_DMA_AUDIO_SIZE, PAGE_SIZE);
	hda_bdl_off = sc->dma_cap_bdl_off + 1024;

	/* 1. Assign SD0 to DSP, build DSP page table & program host HDA BDL */
	sof_stop_stream(sc, SOF_HDA_SD0_BASE);
	em2 = sof_hda_read4(sc, SOF_HDA_EM2);
	sof_hda_write4(sc, SOF_HDA_EM2, em2 | SOF_HDA_EM2_L1SEN);
	ppctl = sof_hda_read4(sc, SOF_HDA_PPCTL);
	sof_hda_write4(sc, SOF_HDA_PPCTL, ppctl | SOF_HDA_PPCTL_GPROCEN |
	    SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD0_IDX));

	bus_write_1(sc->hda_res, SOF_HDA_SD0_BASE + SOF_HDA_SD_STS,
	    SOF_HDA_SD_STS_MASK);

	memset((uint8_t *)sc->dma_kva + sc->dma_cap_bdl_off, 0,
	    SOF_DMA_BDL_SIZE);
	sof_build_compressed_page_table(
	    (uint8_t *)sc->dma_kva + sc->dma_cap_bdl_off,
	    sc->dma_paddr + sc->dma_audio_off, pages);

	ctl = sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CTL);
	ctl = (ctl & SOF_HDA_SD_TAG_MASK) |
	    (SOF_CAPTURE_STREAM_TAG << SOF_HDA_SD_TAG_SHIFT);
	sof_hda_write4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CTL, ctl);

	bus_dmamap_sync(sc->dma_tag, sc->dma_map,
	    BUS_DMASYNC_PREREAD | BUS_DMASYNC_PREWRITE);

	/* 2. Send PCM_PARAMS with page_table physical address in buffer.phy_addr */
	memset(&pcm, 0, sizeof(pcm));
	memset(&pcm_rep, 0, sizeof(pcm_rep));
	pcm.hdr.size = sizeof(pcm);
	pcm.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_PCM_PARAMS;
	pcm.comp_id = sc->dmic_host_comp_id;
	pcm.flags = SOF_PCM_FLAG_XRUN_STOP;
	pcm.params.hdr.size = sizeof(pcm.params);
	pcm.params.buffer.hdr.size = sizeof(pcm.params.buffer);
	pcm.params.buffer.phy_addr =
	    (uint32_t)(sc->dma_paddr + sc->dma_cap_bdl_off);
	pcm.params.buffer.pages = pages;
	pcm.params.buffer.size = SOF_DMA_AUDIO_SIZE;
	pcm.params.direction = SOF_IPC_STREAM_CAPTURE;
	pcm.params.frame_fmt = frame_fmt;
	pcm.params.buffer_fmt = SOF_IPC_BUFFER_INTERLEAVED;
	pcm.params.rate = sc->dmic_fifo_fs;
	pcm.params.stream_tag = SOF_CAPTURE_STREAM_TAG;
	pcm.params.channels = (uint16_t)sc->dmic_channels;
	pcm.params.sample_valid_bytes = (uint16_t)sample_bytes;
	pcm.params.sample_container_bytes = (uint16_t)sample_bytes;
	pcm.params.no_stream_position = 0;
	pcm.params.host_period_bytes = period_bytes;
	for (i = 0; i < MIN(sc->dmic_channels, SOF_IPC_MAX_CHANNELS); i++)
		pcm.params.chmap[i] = (uint16_t)i;

	SOF_DBG(sc, "PCM_PARAMS geometry: pcm=%zu params=%zu hostbuf=%zu phy=0x%08x pages=%u size=%u rate=%u fmt=%u ch=%u period=%u valid=%u container=%u\n",
	    sizeof(pcm), sizeof(pcm.params), sizeof(pcm.params.buffer),
	    pcm.params.buffer.phy_addr, pcm.params.buffer.pages,
	    pcm.params.buffer.size, pcm.params.rate, pcm.params.frame_fmt,
	    pcm.params.channels, pcm.params.host_period_bytes,
	    pcm.params.sample_valid_bytes,
	    pcm.params.sample_container_bytes);

	err = sof_ipc_tx(sc, &pcm, sizeof(pcm), &pcm_rep, sizeof(pcm_rep));
	if (err != 0) {
		bus_size_t toff;
		device_printf(sc->dev, "capture PCM_PARAMS failed: %d\n", err);
		for (toff = 0xe0000; toff < 0xe0400; toff += 16) {
			uint32_t w0 = sof_dsp_read4(sc, toff);
			uint32_t w1 = sof_dsp_read4(sc, toff + 4);
			uint32_t w2 = sof_dsp_read4(sc, toff + 8);
			uint32_t w3 = sof_dsp_read4(sc, toff + 12);
			if (w0 != 0 || w1 != 0 || w2 != 0 || w3 != 0)
				SOF_DBG(sc, "win3[0x%zx]: %08x %08x %08x %08x\n",
				    toff - 0xe0000, w0, w1, w2, w3);
		}
		return (err);
	}
	sc->dmic_posn_off = pcm_rep.posn_offset;

	/* 3. Program SD0 BDL, SPIB & RUN after PCM_PARAMS, then send TRIG_START */
	bdl = (struct sof_bdl_entry *)((uint8_t *)sc->dma_kva + hda_bdl_off);
	for (i = 0; i < SOF_HDA_BDL_ENTRIES; i++) {
		bdl[i].addr = htole64((uint64_t)(sc->dma_paddr +
		    sc->dma_audio_off + i * PAGE_SIZE));
		bdl[i].len = htole32(PAGE_SIZE);
		bdl[i].ioc = htole32(1);
	}

	{
		uint32_t bdl_sum = 0;
		for (i = 0; i < SOF_HDA_BDL_ENTRIES; i++) {
			bdl_sum += bdl[i].len;
			if (i < 4 || i == SOF_HDA_BDL_ENTRIES - 1)
				SOF_DBG(sc, "BDL[%u]: addr=0x%08x len=%u ioc=%u\n", i,
				    (uint32_t)bdl[i].addr, bdl[i].len, bdl[i].ioc);
		}
		SOF_DBG(sc, "BDL verify: entries=%u sum=%u CBL=%u host_period=%u\n",
		    SOF_HDA_BDL_ENTRIES, bdl_sum, SOF_DMA_AUDIO_SIZE,
		    pcm.params.host_period_bytes);
	}

	fmt = SOF_HDA_FMT_BASE_48KHZ | SOF_HDA_FMT_CHAN(sc->dmic_channels) |
	    ((sc->dmic_fifo_bits == 32) ?
	    SOF_HDA_FMT_BITS_32 : SOF_HDA_FMT_BITS_16);
	bdl_paddr = (uint64_t)(sc->dma_paddr + hda_bdl_off);
	sof_hda_write4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CBL, SOF_DMA_AUDIO_SIZE);
	bus_write_2(sc->hda_res, SOF_HDA_SD0_BASE + SOF_HDA_SD_LVI,
	    (uint16_t)(SOF_HDA_BDL_ENTRIES - 1));
	bus_write_2(sc->hda_res, SOF_HDA_SD0_BASE + SOF_HDA_SD_FMT, fmt);
	sof_hda_write4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_BDLPL,
	    (uint32_t)(bdl_paddr & UINT32_MAX));
	sof_hda_write4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_BDLPU,
	    (uint32_t)(bdl_paddr >> 32));
	bus_dmamap_sync(sc->dma_tag, sc->dma_map,
	    BUS_DMASYNC_PREREAD | BUS_DMASYNC_PREWRITE);

	sof_hda_write4(sc, SOF_HDA_SPIBCTL,
	    sof_hda_read4(sc, SOF_HDA_SPIBCTL) &
	    ~SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD0_IDX));
	sof_hda_write4(sc, SOF_HDA_INTSTS,
	    (1U << SOF_HDA_SD0_IDX) | (1U << SOF_HDA_SD7_IDX));
	sof_hda_write4(sc, SOF_HDA_INTCTL,
	    sc->suspended ? 0 : SOF_HDA_INTCTL_GIE |
	    (1U << SOF_HDA_SD0_IDX) | (1U << SOF_HDA_SD7_IDX));
	sof_hda_write4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CTL,
	    ctl | SOF_HDA_SD_CTL_IOCE | SOF_HDA_SD_CTL_FEIE |
	    SOF_HDA_SD_CTL_DEIE);
	SOF_DBG(sc, "SD0 setup: FMT=0x%04x LVI=%u BDL=0x%08x:%08x INTCTL=0x%08x\n",
	    bus_read_2(sc->hda_res, SOF_HDA_SD0_BASE + SOF_HDA_SD_FMT),
	    bus_read_2(sc->hda_res, SOF_HDA_SD0_BASE + SOF_HDA_SD_LVI),
	    sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_BDLPU),
	    sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_BDLPL),
	    sof_hda_read4(sc, SOF_HDA_INTCTL));

	memset(&trig, 0, sizeof(trig));
	trig.hdr.size = sizeof(trig);
	trig.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_TRIG_START;
	trig.comp_id = sc->dmic_host_comp_id;

	err = sof_ipc_tx(sc, &trig, sizeof(trig), reply, sizeof(reply));
	if (err != 0) {
		device_printf(sc->dev,
		    "cyclic capture TRIG_START failed: %d\n", err);
		sof_stop_stream(sc, SOF_HDA_SD0_BASE);
		return (err);
	}
	DELAY(5000);

	ctl = sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CTL);
	sof_hda_write4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CTL,
	    ctl | SOF_HDA_SD_CTL_RUN);

	sc->dmic_streaming = true;
	SOF_DBG(sc, "DMIC cyclic capture ring running (%u KB @ %u Hz, %u-bit, posn_off=0x%x SD0 CTL=0x%08x LPIB=0x%x CBL=0x%x)\n",
	    SOF_DMA_AUDIO_SIZE / 1024, sc->dmic_fifo_fs, sc->dmic_fifo_bits,
	    sc->dmic_posn_off,
	    sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CTL),
	    sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_LPIB),
	    sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CBL));

	return (0);
}

static void
sof_stop_cyclic_capture(struct sof_softc *sc)
{
	struct sof_ipc_stream trig;
	uint8_t reply[SOF_IPC_MSG_MAX_SIZE];
	int err;

	if (!sc->dmic_streaming)
		return;

	memset(&trig, 0, sizeof(trig));
	trig.hdr.size = sizeof(trig);
	trig.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_TRIG_STOP;
	trig.comp_id = sc->dmic_host_comp_id;
	err = sof_ipc_tx(sc, &trig, sizeof(trig), reply, sizeof(reply));
	if (err != 0)
		device_printf(sc->dev, "capture TRIG_STOP failed: %d\n", err);

	trig.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_PCM_FREE;
	err = sof_ipc_tx(sc, &trig, sizeof(trig), reply, sizeof(reply));
	if (err != 0)
		device_printf(sc->dev, "capture PCM_FREE failed: %d\n", err);
	else
		SOF_DBG(sc, "capture PCM_FREE accepted\n");

	sof_stop_stream(sc, SOF_HDA_SD0_BASE);
	sof_hda_write4(sc, SOF_HDA_INTCTL, 0);
	sc->dmic_streaming = false;
}

static bool
sof_playback_stream_window(struct sof_softc *sc, bus_size_t *stream_off,
    uint32_t *stream_size)
{
	const uint8_t *fw = sc->fw_blob.data;
	uint32_t header[4], elem[2], window[4], entry[6];
	size_t offset, end, size, index;
	uint64_t base;

	if (sc->fw_blob.size < sizeof(header))
		return (false);
	memcpy(header, fw, sizeof(header));
	if (le32toh(header[0]) != 0x6e614d58U)
		return (false);
	end = le32toh(header[1]);
	offset = le32toh(header[2]);
	if (offset < sizeof(header) || offset > end || end > sc->fw_blob.size)
		return (false);
	while (offset + sizeof(elem) <= end) {
		memcpy(elem, fw + offset, sizeof(elem));
		size = le32toh(elem[1]);
		if (size < sizeof(elem) || size > end - offset)
			return (false);
		if (le32toh(elem[0]) == 1 && size >= sizeof(elem) + sizeof(window)) {
			memcpy(window, fw + offset + sizeof(elem), sizeof(window));
			if (le32toh(window[1]) != SOF_IPC_FW_READY ||
			    le32toh(window[2]) != 1 || le32toh(window[3]) > 16 ||
			    le32toh(window[3]) >
			    (size - sizeof(elem) - sizeof(window)) / sizeof(entry))
				return (false);
			for (index = 0; index < le32toh(window[3]); index++) {
				memcpy(entry, fw + offset + sizeof(elem) + sizeof(window) +
				    index * sizeof(entry), sizeof(entry));
				if (le32toh(entry[1]) != 4)
					continue;
				if (le32toh(entry[4]) > 0x20000U ||
				    le32toh(entry[5]) > 0x20000U - le32toh(entry[4]))
					return (false);
				base = 0x80000ULL + 0x20000ULL * le32toh(entry[2]) +
				    le32toh(entry[5]);
				if (base > rman_get_size(sc->dsp_res) ||
				    le32toh(entry[4]) > rman_get_size(sc->dsp_res) - base)
					return (false);
				*stream_off = (bus_size_t)base;
				*stream_size = le32toh(entry[4]);
				return (true);
			}
			return (false);
		}
		offset += size;
	}
	return (false);
}

static int
sof_prepare_playback_link(struct sof_softc *sc)
{
	bus_size_t bar_len, pp, ml, cap, next, base, pplc;
	uint32_t header, gcap, streams, input_streams, link_index, count, index;
	uint32_t ctl, ppctl;
	uint16_t idv;
	int err;

	bar_len = rman_get_size(sc->hda_res);
	pp = 0;
	ml = 0;
	cap = sof_hda_read4(sc, 0x14) & 0xffff;
	for (index = 0; index < 10 && cap != 0; index++) {
		if (cap + 8 > bar_len || (cap & 3) != 0)
			return (EINVAL);
		header = sof_hda_read4(sc, cap);
		if (header == UINT32_MAX)
			return (EIO);
		if (((header >> 16) & 0x0fff) == 2)
			ml = cap;
		else if (((header >> 16) & 0x0fff) == 3)
			pp = cap;
		next = header & 0xffff;
		if (next == cap)
			return (EINVAL);
		cap = next;
	}
	if (pp == 0 || ml == 0 || pp + 4 != SOF_HDA_PPCTL)
		return (ENXIO);
	gcap = sof_hda_read4(sc, SOF_HDA_GCAP);
	input_streams = (gcap >> 8) & 0x0f;
	streams = input_streams + ((gcap >> 12) & 0x0f);
	link_index = input_streams + SOF_PLAYBACK_STREAM_TAG - 1;
	if (gcap == UINT32_MAX || link_index >= streams || link_index >= 30)
		return (EINVAL);
	pplc = pp + 0x10 + 0x10 * streams + 0x10 * link_index;
	if (pplc + 0x10 > bar_len)
		return (EINVAL);
	count = sof_hda_read4(sc, ml + 4);
	if (count == UINT32_MAX || count >= 16)
		return (EINVAL);
	base = 0;
	for (index = 0; index <= count; index++) {
		bus_size_t candidate = ml + 0x40 + index * 0x40;
		if (candidate + 0x10 > bar_len)
			return (EINVAL);
		if ((bus_read_2(sc->hda_res, candidate + 12) & 1U) != 0) {
			base = candidate;
			break;
		}
	}
	if (base == 0 || (sof_hda_read4(sc, base + 4) & (1U << 23)) == 0)
		return (ENXIO);
	ctl = sof_hda_read4(sc, pplc);
	if (ctl == UINT32_MAX || (ctl & SOF_HDA_SD_CTL_RUN) != 0)
		return (EBUSY);
	ppctl = sof_hda_read4(sc, SOF_HDA_PPCTL);
	idv = bus_read_2(sc->hda_res, base + 8);
	sc->play_link_stream_off = pplc;
	sc->play_link_idv_off = base + 8;
	sc->play_link_proc_bit = SOF_HDA_SD_STREAM_BIT(link_index);
	sc->play_link_proc_was_set = (ppctl & sc->play_link_proc_bit) != 0;
	sc->play_link_idv_was_set = (idv & (1U << SOF_PLAYBACK_STREAM_TAG)) != 0;
	sof_hda_write4(sc, SOF_HDA_PPCTL,
	    ppctl | SOF_HDA_PPCTL_GPROCEN | sc->play_link_proc_bit);
	sof_hda_write4(sc, pplc, ctl | SOF_HDA_SD_CTL_RST);
	err = sof_wait_bits(sc->hda_res, pplc, SOF_HDA_SD_CTL_RST,
	    SOF_HDA_SD_CTL_RST, SOF_TIMEOUT_SHORT_US);
	if (err != 0)
		return (err);
	sof_hda_write4(sc, pplc, ctl & ~SOF_HDA_SD_CTL_RST);
	err = sof_wait_bits(sc->hda_res, pplc, SOF_HDA_SD_CTL_RST, 0,
	    SOF_TIMEOUT_SHORT_US);
	if (err != 0)
		return (err);
	ctl = sof_hda_read4(sc, pplc);
	ctl = (ctl & ~((0x0fU << SOF_HDA_SD_TAG_SHIFT) |
	    SOF_HDA_SD_CTL_RUN | SOF_HDA_SD_CTL_RST)) |
	    (SOF_PLAYBACK_STREAM_TAG << SOF_HDA_SD_TAG_SHIFT);
	sof_hda_write4(sc, pplc, ctl);
	bus_write_2(sc->hda_res, pplc + 4,
	    SOF_HDA_FMT_BITS_24 | SOF_HDA_FMT_CHAN(SOF_DEFAULT_CHANNELS));
	bus_write_2(sc->hda_res, base + 8,
	    idv | (1U << SOF_PLAYBACK_STREAM_TAG));
	if (bus_read_2(sc->hda_res, pplc + 4) != 0x0031 ||
	    (sof_hda_read4(sc, pplc) & (0x0fU << SOF_HDA_SD_TAG_SHIFT)) !=
	    (SOF_PLAYBACK_STREAM_TAG << SOF_HDA_SD_TAG_SHIFT))
		return (EIO);
	SOF_DBG(sc, "playback HDA link: PPLC=0x%zx stream_index=%u link=0x%zx format=0x%04x CTL=0x%08x LOSIDV=0x%04x\n",
	    pplc, link_index, base, bus_read_2(sc->hda_res, pplc + 4),
	    sof_hda_read4(sc, pplc), bus_read_2(sc->hda_res, base + 8));
	SOF_DBG(sc, "playback PPLC: LLP=0x%08x%08x FMT=0x%04x CTL=0x%08x\n",
	    sof_hda_read4(sc, pplc + 12), sof_hda_read4(sc, pplc + 8),
	    bus_read_2(sc->hda_res, pplc + 4), sof_hda_read4(sc, pplc));

	return (0);
}

static int
sof_playback_dai_config(struct sof_softc *sc, bool enable)
{
	struct sof_ipc_dai_config cfg;
	struct sof_ipc_reply reply;
	int err;

	memset(&cfg, 0, sizeof(cfg));
	cfg.hdr.size = sizeof(cfg);
	cfg.hdr.cmd = SOF_IPC_GLB_DAI_MSG | SOF_IPC_DAI_CONFIG;
	cfg.type = SOF_DAI_INTEL_HDA;
	cfg.dai_index = sc->play_dai_index;
	cfg.flags = enable ? SOF_DAI_CONFIG_FLAGS_HW_PARAMS :
	    SOF_DAI_CONFIG_FLAGS_HW_FREE;
	cfg.hda.link_dma_ch = enable ? SOF_PLAYBACK_STREAM_TAG - 1 : UINT32_MAX;
	cfg.hda.rate = SOF_DEFAULT_SAMPLE_RATE;
	cfg.hda.channels = SOF_DEFAULT_CHANNELS;
	err = sof_ipc_tx(sc, &cfg, sizeof(cfg), &reply, sizeof(reply));
	if (err != 0)
		device_printf(sc->dev, "playback DAI_CONFIG %s failed: %d\n",
		    enable ? "HW_PARAMS" : "HW_FREE", err);
	else
		SOF_DBG(sc, "playback DAI_CONFIG %s accepted\n",
		    enable ? "HW_PARAMS" : "HW_FREE");
	return (err);
}

static void
sof_playback_log_state(struct sof_softc *sc, const char *stage)
{
	uint32_t link_ctl, link_low, link_high, host_low, host_high;
	uint16_t idv;
	bus_size_t pos_off;

	if (sof_debug < 1)
		return;
	link_ctl = link_low = link_high = host_low = host_high = UINT32_MAX;
	idv = UINT16_MAX;
	if (sc->play_link_stream_off != 0) {
		link_ctl = sof_hda_read4(sc, sc->play_link_stream_off);
		link_low = sof_hda_read4(sc, sc->play_link_stream_off + 8);
		link_high = sof_hda_read4(sc, sc->play_link_stream_off + 12);
		idv = bus_read_2(sc->hda_res, sc->play_link_idv_off);
	}
	if (sc->play_pcm_prepared && sc->play_stream_off != 0 &&
	    sc->play_posn_offset != UINT32_MAX) {
		pos_off = sc->play_stream_off + sc->play_posn_offset +
		    offsetof(struct sof_ipc_stream_posn, host_posn);
		host_low = sof_dsp_read4(sc, pos_off);
		host_high = sof_dsp_read4(sc, pos_off + sizeof(uint32_t));
	}
	SOF_DBG(sc, "playback state %s: SD7_CTL=0x%08x SD7_LPIB=%u PPLC_CTL=0x%08x PPLC_LLP=0x%08x%08x LOSIDV=0x%04x PPCTL=0x%08x host_posn=0x%08x%08x\n",
	    stage, sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL),
	    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB),
	    link_ctl, link_high, link_low, idv, sof_hda_read4(sc, SOF_HDA_PPCTL),
	    host_high, host_low);
}

static int
sof_start_silent_playback(struct sof_softc *sc, bool verify)
{
	struct sof_bdl_entry *bdl;
	struct sof_ipc_pcm_params pcm;
	struct sof_ipc_pcm_params_reply pcm_rep;
	struct sof_ipc_stream trig;
	struct sof_ipc_reply reply;
	uint32_t trace_words[256];
	bus_size_t stream_off;
	uint64_t bdl_paddr;
	uint32_t ctl, ppctl, index, sum, first_pos, second_pos, max_pos;
	uint32_t link_first, link_second, link_ctl, dpib_first, dpib_second;
	uint32_t stream_size, host_first, host_second, posn_comp, posn_flags;
	bool stream_valid;
	int err;

	if (!sc->play_pipe_ready)
		return (ENOENT);
	if (sc->play_dma_tag == NULL) {
		err = sof_playback_dma_alloc(sc);
		if (err != 0)
			return (err);
	}
	sof_stop_stream(sc, SOF_HDA_SD7_BASE);
	ctl = sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    (ctl & ~SOF_HDA_SD_CTL_RUN) | SOF_HDA_SD_CTL_RST);
	err = sof_wait_bits(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, SOF_HDA_SD_CTL_RST, SOF_TIMEOUT_SHORT_US);
	if (err != 0)
		return (err);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    ctl & ~(SOF_HDA_SD_CTL_RST | SOF_HDA_SD_CTL_RUN));
	err = sof_wait_bits(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, 0, SOF_TIMEOUT_SHORT_US);
	if (err != 0)
		return (err);
	bus_write_1(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_STS,
	    SOF_HDA_SD_STS_MASK);
	ppctl = sof_hda_read4(sc, SOF_HDA_PPCTL);
	sc->play_host_proc_saved = true;
	sc->play_host_proc_was_set =
	    (ppctl & SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD7_IDX)) != 0;
	sof_hda_write4(sc, SOF_HDA_PPCTL, ppctl | SOF_HDA_PPCTL_GPROCEN |
	    SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD7_IDX));
	sof_build_compressed_page_table((uint8_t *)sc->play_dma_kva +
	    SOF_PLAYBACK_TABLE_OFF, sc->play_dma_paddr + SOF_PLAYBACK_AUDIO_OFF,
	    SOF_PLAYBACK_RING_SIZE / PAGE_SIZE);
	bdl = (struct sof_bdl_entry *)((uint8_t *)sc->play_dma_kva +
	    SOF_PLAYBACK_BDL_OFF);
	sum = 0;
	for (index = 0; index < SOF_PLAYBACK_RING_SIZE / PAGE_SIZE; index++) {
		bdl[index].addr = htole64(sc->play_dma_paddr +
		    SOF_PLAYBACK_AUDIO_OFF + index * PAGE_SIZE);
		bdl[index].len = htole32(PAGE_SIZE);
		bdl[index].ioc = 0;
		sum += PAGE_SIZE;
	}
	bdl_paddr = sc->play_dma_paddr + SOF_PLAYBACK_BDL_OFF;
	ctl = (SOF_PLAYBACK_HOST_STREAM_TAG << SOF_HDA_SD_TAG_SHIFT) |
	    SOF_HDA_SD_CTL_IOCE | SOF_HDA_SD_CTL_FEIE | SOF_HDA_SD_CTL_DEIE;
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL, ctl);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CBL,
	    SOF_PLAYBACK_RING_SIZE);
	bus_write_2(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_LVI,
	    SOF_PLAYBACK_RING_SIZE / PAGE_SIZE - 1);
	bus_write_2(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_FMT,
	    SOF_HDA_FMT_BASE_48KHZ | SOF_HDA_FMT_BITS_32 |
	    SOF_HDA_FMT_CHAN(SOF_DEFAULT_CHANNELS));
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_BDLPL,
	    (uint32_t)bdl_paddr);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_BDLPU,
	    (uint32_t)(bdl_paddr >> 32));
	sof_hda_write4(sc, SOF_HDA_SPIBCTL,
	    sof_hda_read4(sc, SOF_HDA_SPIBCTL) &
	    ~SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD7_IDX));
	bus_dmamap_sync(sc->play_dma_tag, sc->play_dma_map, BUS_DMASYNC_PREWRITE);
	SOF_DBG(sc, "playback BDL verify: entries=%lu sum=%u CBL=%u LVI=%u host_period=%lu FMT=0x%04x BDL=0x%jx audio=0x%jx\n",
	    (u_long)(SOF_PLAYBACK_RING_SIZE / PAGE_SIZE), sum,
	    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CBL),
	    bus_read_2(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_LVI),
	    (u_long)PAGE_SIZE,
	    bus_read_2(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_FMT),
	    (uintmax_t)bdl_paddr,
	    (uintmax_t)(sc->play_dma_paddr + SOF_PLAYBACK_AUDIO_OFF));
	err = sof_prepare_playback_link(sc);
	if (err != 0) {
		device_printf(sc->dev, "playback HDA link setup failed: %d\n", err);
		return (err);
	}
	sof_playback_log_state(sc, "before DAI HW_PARAMS");
	err = sof_playback_dai_config(sc, true);
	if (err != 0)
		return (err);
	memset(&pcm, 0, sizeof(pcm));
	memset(&pcm_rep, 0, sizeof(pcm_rep));
	pcm.hdr.size = sizeof(pcm);
	pcm.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_PCM_PARAMS;
	pcm.comp_id = sc->play_host_comp_id;
	pcm.flags = SOF_PCM_FLAG_XRUN_STOP;
	pcm.params.hdr.size = sizeof(pcm.params);
	pcm.params.buffer.hdr.size = sizeof(pcm.params.buffer);
	pcm.params.buffer.phy_addr = (uint32_t)(sc->play_dma_paddr +
	    SOF_PLAYBACK_TABLE_OFF);
	pcm.params.buffer.pages = SOF_PLAYBACK_RING_SIZE / PAGE_SIZE;
	pcm.params.buffer.size = SOF_PLAYBACK_RING_SIZE;
	pcm.params.direction = SOF_IPC_STREAM_PLAYBACK;
	pcm.params.frame_fmt = SOF_IPC_FRAME_S32_LE;
	pcm.params.buffer_fmt = SOF_IPC_BUFFER_INTERLEAVED;
	pcm.params.rate = SOF_DEFAULT_SAMPLE_RATE;
	pcm.params.stream_tag = SOF_PLAYBACK_HOST_STREAM_TAG;
	pcm.params.channels = SOF_DEFAULT_CHANNELS;
	pcm.params.sample_valid_bytes = 4;
	pcm.params.sample_container_bytes = 4;
	pcm.params.host_period_bytes = PAGE_SIZE;
	SOF_DBG(sc, "playback PCM_PARAMS format=%u valid_bytes=%u container_bytes=%u host_period=%u\n",
	    pcm.params.frame_fmt, pcm.params.sample_valid_bytes,
	    pcm.params.sample_container_bytes, pcm.params.host_period_bytes);
	for (index = 0; index < SOF_DEFAULT_CHANNELS; index++)
		pcm.params.chmap[index] = index;
	err = sof_ipc_tx(sc, &pcm, sizeof(pcm), &pcm_rep, sizeof(pcm_rep));
	if (err != 0) {
		device_printf(sc->dev, "playback PCM_PARAMS failed: %d\n", err);
		return (err);
	}
	SOF_DBG(sc, "playback PCM_PARAMS accepted: host=%u tag=%u page_table=0x%08x posn_offset=0x%x\n",
	    pcm.comp_id, pcm.params.stream_tag, pcm.params.buffer.phy_addr,
	    pcm_rep.posn_offset);
	stream_valid = sof_playback_stream_window(sc, &stream_off, &stream_size) &&
	    pcm_rep.posn_offset <= stream_size &&
	    sizeof(struct sof_ipc_stream_posn) <= stream_size - pcm_rep.posn_offset &&
	    pcm_rep.posn_offset % sizeof(struct sof_ipc_stream_posn) == 0;
	sc->play_stream_off = stream_valid ? stream_off : 0;
	sc->play_posn_offset = stream_valid ? pcm_rep.posn_offset : UINT32_MAX;
	sc->play_pcm_prepared = true;
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    ctl | SOF_HDA_SD_CTL_RUN);
	err = sof_wait_bits(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RUN, SOF_HDA_SD_CTL_RUN, SOF_TIMEOUT_SHORT_US);
	if (err != 0) {
		device_printf(sc->dev,
		    "playback host SD7 RUN wait failed: err=%d CTL=0x%08x STS=0x%02x LPIB=%u CBL=%u LVI=%u\n",
		    err, sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL),
		    bus_read_1(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_STS),
		    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB),
		    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CBL),
		    bus_read_2(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_LVI));
		return (err);
	}
	SOF_DBG(sc, "playback host SD7 RUN before TRIG_START: link=0x%08x SD7=0x%08x PPCTL=0x%08x\n",
	    sof_hda_read4(sc, sc->play_link_stream_off),
	    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL),
	    sof_hda_read4(sc, SOF_HDA_PPCTL));
	first_pos = sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB);
	dpib_first = sof_hda_read4(sc, SOF_HDA_DPIB(SOF_HDA_SD7_IDX));
	link_first = sof_hda_read4(sc, sc->play_link_stream_off + 8);
	host_first = 0;
	if (stream_valid)
		host_first = sof_dsp_read4(sc, stream_off + pcm_rep.posn_offset +
		    offsetof(struct sof_ipc_stream_posn, host_posn));
	memset(&trig, 0, sizeof(trig));
	trig.hdr.size = sizeof(trig);
	trig.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_TRIG_START;
	trig.comp_id = sc->play_host_comp_id;
	err = sof_ipc_tx(sc, &trig, sizeof(trig), &reply, sizeof(reply));
	if (err != 0) {
		device_printf(sc->dev, "playback TRIG_START failed: %d\n", err);
		return (err);
	}
	sc->play_streaming = true;
	SOF_DBG(sc, "playback TRIG_START accepted\n");
	link_ctl = sof_hda_read4(sc, sc->play_link_stream_off);
	sof_hda_write4(sc, sc->play_link_stream_off,
	    link_ctl | SOF_HDA_SD_CTL_RUN);
	err = sof_wait_bits(sc->hda_res, sc->play_link_stream_off,
	    SOF_HDA_SD_CTL_RUN, SOF_HDA_SD_CTL_RUN, SOF_TIMEOUT_SHORT_US);
	if (sof_debug >= 1) {
		for (index = 0; index < nitems(trace_words); index++)
			trace_words[index] = sof_dsp_read4(sc, 0xe0000 + index * 4);
		SOF_DBG(sc, "playback early trace begin: PPLC poll=%d\n", err);
		for (index = 0; index < nitems(trace_words); index += 4)
			SOF_DBG(sc, "earlywin3[0x%x]: %08x %08x %08x %08x\n",
			    index * 4, trace_words[index], trace_words[index + 1],
			    trace_words[index + 2], trace_words[index + 3]);
		SOF_DBG(sc, "playback early trace end\n");
	}
	sof_playback_log_state(sc, "after PPLC poll");
	if (err != 0) {
		device_printf(sc->dev,
		    "playback PPLC RUN after TRIG_START failed: err=%d CTL=0x%08x LLP=0x%08x%08x\n",
		    err, sof_hda_read4(sc, sc->play_link_stream_off),
		    sof_hda_read4(sc, sc->play_link_stream_off + 12),
		    sof_hda_read4(sc, sc->play_link_stream_off + 8));
		return (err);
	}
	SOF_DBG(sc, "playback PPLC RUN after TRIG_START accepted: CTL=0x%08x\n",
	    sof_hda_read4(sc, sc->play_link_stream_off));
	if (!verify)
		return (0);
	max_pos = 0;
	for (index = 0; index < 1000; index++) {
		DELAY(100);
		second_pos = sof_hda_read4(sc,
		    SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB);
		if (second_pos != UINT32_MAX && second_pos > max_pos)
			max_pos = second_pos;
	}
	second_pos = sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB);
	dpib_second = sof_hda_read4(sc, SOF_HDA_DPIB(SOF_HDA_SD7_IDX));
	link_second = sof_hda_read4(sc, sc->play_link_stream_off + 8);
	if (stream_valid) {
		host_second = sof_dsp_read4(sc, stream_off + pcm_rep.posn_offset +
		    offsetof(struct sof_ipc_stream_posn, host_posn));
		posn_comp = sof_dsp_read4(sc, stream_off + pcm_rep.posn_offset +
		    offsetof(struct sof_ipc_stream_posn, comp_id));
		posn_flags = sof_dsp_read4(sc, stream_off + pcm_rep.posn_offset +
		    offsetof(struct sof_ipc_stream_posn, flags));
		SOF_DBG(sc, "playback stream box BAR4=0x%zx posn_offset=0x%x comp=%u flags=0x%08x host_posn_low=%u->%u\n",
		    stream_off, pcm_rep.posn_offset, posn_comp, posn_flags,
		    host_first, host_second);
	} else {
		device_printf(sc->dev,
		    "playback stream box unavailable for posn_offset=0x%x\n",
		    pcm_rep.posn_offset);
	}
	ctl = sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL);
	SOF_DBG(sc, "playback HDA link: CTL=0x%08x LLP=%u->%u\n",
	    sof_hda_read4(sc, sc->play_link_stream_off), link_first, link_second);
	SOF_DBG(sc, "playback positions pre-trigger->100ms: SD7 LPIB[0x%x]=%u->%u DPIB[0x%x]=%u->%u link LLP[0x%zx]=%u->%u\n",
	    SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB, first_pos, second_pos,
	    SOF_HDA_DPIB(SOF_HDA_SD7_IDX), dpib_first, dpib_second,
	    sc->play_link_stream_off + 8, link_first, link_second);
	SOF_DBG(sc, "silent playback SD7: CTL=0x%08x LPIB=%u->%u max=%u STS=0x%02x\n",
	    ctl, first_pos, second_pos, max_pos,
	    bus_read_1(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_STS));
	SOF_DBG(sc, "silent playback diagnostic: PPCTL=0x%08x SD7 DPIB=%u LDP=%u SD8 CTL=0x%08x LPIB=%u DPIB=%u LDP=%u\n",
	    sof_hda_read4(sc, SOF_HDA_PPCTL),
	    sof_hda_read4(sc, SOF_HDA_DPIB(7)),
	    sof_hda_read4(sc, SOF_HDA_PPHC_LDPL(7)),
	    sof_hda_read4(sc, SOF_HDA_SD7_BASE + 0x20 + SOF_HDA_SD_CTL),
	    sof_hda_read4(sc, SOF_HDA_SD7_BASE + 0x20 + SOF_HDA_SD_LPIB),
	    sof_hda_read4(sc, SOF_HDA_DPIB(8)),
	    sof_hda_read4(sc, SOF_HDA_PPHC_LDPL(8)));
	if ((ctl & SOF_HDA_SD_CTL_RUN) == 0 || first_pos == UINT32_MAX ||
	    second_pos == UINT32_MAX || first_pos == second_pos ||
	    link_first == UINT32_MAX || link_second == UINT32_MAX ||
	    link_first == link_second)
		return (EIO);
	return (0);
}

static void
sof_stop_silent_playback(struct sof_softc *sc)
{
	struct sof_ipc_stream trig;
	struct sof_ipc_reply reply;
	uint32_t link_stop_ctl;
	int err, link_err;

	if (sc->play_dma_tag == NULL)
		return;
	if (!sc->play_streaming && !sc->play_pcm_prepared &&
	    sc->play_link_stream_off == 0 && !sc->play_host_proc_saved)
		return;
	link_stop_ctl = UINT32_MAX;
	link_err = 0;
	sof_playback_log_state(sc, "before stop");
	if (sc->play_streaming && sc->dsp_ready) {
		memset(&trig, 0, sizeof(trig));
		trig.hdr.size = sizeof(trig);
		trig.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_TRIG_STOP;
		trig.comp_id = sc->play_host_comp_id;
		err = sof_ipc_tx(sc, &trig, sizeof(trig), &reply, sizeof(reply));
		if (err != 0)
			device_printf(sc->dev, "playback TRIG_STOP failed: %d\n", err);
		else
			SOF_DBG(sc, "playback TRIG_STOP accepted\n");
	}
	if (sc->play_pcm_prepared && sc->dsp_ready)
		(void)sof_playback_dai_config(sc, false);
	sof_stop_stream(sc, SOF_HDA_SD7_BASE);
	if (sc->play_link_stream_off != 0) {
		uint32_t ctl = sof_hda_read4(sc, sc->play_link_stream_off);
		sof_hda_write4(sc, sc->play_link_stream_off,
		    ctl & ~SOF_HDA_SD_CTL_RUN);
		link_err = sof_wait_bits(sc->hda_res, sc->play_link_stream_off,
		    SOF_HDA_SD_CTL_RUN, 0, SOF_TIMEOUT_SHORT_US);
		if (link_err != 0) {
			ctl = sof_hda_read4(sc, sc->play_link_stream_off);
			sof_hda_write4(sc, sc->play_link_stream_off,
			    (ctl & ~SOF_HDA_SD_CTL_RUN) | SOF_HDA_SD_CTL_RST);
			link_err = sof_wait_bits(sc->hda_res,
			    sc->play_link_stream_off, SOF_HDA_SD_CTL_RST,
			    SOF_HDA_SD_CTL_RST, SOF_TIMEOUT_SHORT_US);
			sof_hda_write4(sc, sc->play_link_stream_off,
			    ctl & ~(SOF_HDA_SD_CTL_RUN | SOF_HDA_SD_CTL_RST));
			if (link_err == 0)
				link_err = sof_wait_bits(sc->hda_res,
				    sc->play_link_stream_off,
				    SOF_HDA_SD_CTL_RUN | SOF_HDA_SD_CTL_RST, 0,
				    SOF_TIMEOUT_SHORT_US);
		}
		link_stop_ctl = sof_hda_read4(sc, sc->play_link_stream_off);
	}
	if (sc->play_pcm_prepared && sc->dsp_ready) {
		memset(&trig, 0, sizeof(trig));
		trig.hdr.size = sizeof(trig);
		trig.hdr.cmd = SOF_IPC_GLB_STREAM_MSG | SOF_IPC_STREAM_PCM_FREE;
		trig.comp_id = sc->play_host_comp_id;
		err = sof_ipc_tx(sc, &trig, sizeof(trig), &reply, sizeof(reply));
		if (err != 0)
			device_printf(sc->dev, "playback PCM_FREE failed: %d\n", err);
		else
			SOF_DBG(sc, "playback PCM_FREE accepted\n");
	}
	if (link_err != 0 && sc->play_link_stream_off != 0) {
		uint32_t ctl = sof_hda_read4(sc, sc->play_link_stream_off);
		sof_hda_write4(sc, sc->play_link_stream_off,
		    ctl & ~SOF_HDA_SD_CTL_RUN);
		link_err = sof_wait_bits(sc->hda_res, sc->play_link_stream_off,
		    SOF_HDA_SD_CTL_RUN, 0, SOF_TIMEOUT_SHORT_US);
		link_stop_ctl = sof_hda_read4(sc, sc->play_link_stream_off);
		if (link_err != 0)
			device_printf(sc->dev,
			    "playback HDA link failed to stop: CTL=0x%08x\n",
			    link_stop_ctl);
	}
	sof_playback_log_state(sc, "after stop before restore");
	sc->play_pcm_prepared = false;
	sc->play_streaming = false;
	if (sc->play_link_stream_off != 0 && link_err == 0) {
		if (!sc->play_link_idv_was_set) {
			uint16_t idv = bus_read_2(sc->hda_res, sc->play_link_idv_off);
			bus_write_2(sc->hda_res, sc->play_link_idv_off,
			    idv & ~(1U << SOF_PLAYBACK_STREAM_TAG));
		}
		if (!sc->play_link_proc_was_set)
			sof_hda_write4(sc, SOF_HDA_PPCTL,
			    sof_hda_read4(sc, SOF_HDA_PPCTL) & ~sc->play_link_proc_bit);
		sc->play_link_idv_was_set = false;
		sc->play_link_proc_was_set = false;
		sc->play_link_stream_off = 0;
	}
	if (sc->play_host_proc_saved) {
		if (!sc->play_host_proc_was_set)
			sof_hda_write4(sc, SOF_HDA_PPCTL, sof_hda_read4(sc, SOF_HDA_PPCTL) & ~SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD7_IDX));
		sc->play_host_proc_saved = false;
	}
	SOF_DBG(sc, "playback stopped: SD7 CTL=0x%08x link CTL=0x%08x PPCTL=0x%08x\n",
	    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL),
	    link_stop_ctl, sof_hda_read4(sc, SOF_HDA_PPCTL));
}

void *
sof_dsp_playback_buffer(struct sof_softc *sc)
{
	if (sc->play_dma_kva == NULL)
		return (NULL);
	return ((uint8_t *)sc->play_dma_kva + SOF_PLAYBACK_AUDIO_OFF);
}

int
sof_dsp_playback_start(struct sof_softc *sc)
{
	int err;

	if (sc->ipc_version == SOF_IPC_V4)
		return (sc->play_pipe_ready && sc->play_dma_kva != NULL ? 0 : ENXIO);
	if (sc->play_streaming)
		return (0);
	err = sof_start_silent_playback(sc, false);
	if (err != 0)
		sof_stop_silent_playback(sc);
	return (err);
}

void
sof_dsp_playback_stop(struct sof_softc *sc)
{
	if (sc->ipc_version == SOF_IPC_V4) {
		if (sc->play_dma_kva != NULL) {
			memset(sof_dsp_playback_buffer(sc), 0, SOF_PLAYBACK_RING_SIZE);
			bus_dmamap_sync(sc->play_dma_tag, sc->play_dma_map,
			    BUS_DMASYNC_PREWRITE);
		}
		return;
	}
	sof_stop_silent_playback(sc);
}

uint32_t
sof_dsp_playback_rawpos(struct sof_softc *sc)
{
	bus_size_t pos_off;
	uint64_t host_pos;
	uint32_t pos, high, high_check;

	if (sc->ipc_version == SOF_IPC_V4) {
		if (!sc->play_pipe_ready)
			return (0);
		pos = sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB);
		return (pos == UINT32_MAX ? 0 : pos % SOF_PLAYBACK_RING_SIZE);
	}
	if (!sc->play_streaming)
		return (0);
	if (sc->play_stream_off != 0 && sc->play_posn_offset != UINT32_MAX) {
		pos_off = sc->play_stream_off + sc->play_posn_offset +
		    offsetof(struct sof_ipc_stream_posn, host_posn);
		high = sof_dsp_read4(sc, pos_off + sizeof(uint32_t));
		pos = sof_dsp_read4(sc, pos_off);
		high_check = sof_dsp_read4(sc, pos_off + sizeof(uint32_t));
		host_pos = ((uint64_t)high << 32) | pos;
		if (high == high_check && host_pos != 0 && host_pos != UINT64_MAX)
			return (host_pos % SOF_PLAYBACK_RING_SIZE);
	}
	pos = sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB);
	return (pos == UINT32_MAX ? 0 : pos % SOF_PLAYBACK_RING_SIZE);
}

static const char *
sof_nhlt_topology_name(struct sof_softc *sc, const char *override,
    bool manual)
{
	if (override != NULL && override[0] != '\0')
		return (override);
	if (!manual && sc->nhlt_dmic_channels == 1)
		return ("sof-hda-generic-1ch");
	if (!manual && sc->nhlt_dmic_channels == 4)
		return ("sof-hda-generic-4ch");
	return (sc->chip->default_tplg);
}

static int
sof_load_topology(struct sof_softc *sc, const char **name, bool manual)
{
	const char *candidates[3];
	unsigned count, index;
	int error;

	if (manual)
		return (sof_load_blob(sc, *name, ".tplg",
		    &sc->tplg_blob));
	count = 0;
	if (sc->nhlt_dmic_mask & 4)
		candidates[count++] = "sof-hda-generic-4ch";
	if (sc->nhlt_dmic_mask & 2)
		candidates[count++] = "sof-hda-generic-2ch";
	if (sc->nhlt_dmic_mask & 1)
		candidates[count++] = "sof-hda-generic-1ch";
	if (count == 0)
		candidates[count++] = sc->chip->default_tplg;
	for (index = 0; index < count; index++) {
		*name = candidates[index];
		error = sof_load_blob(sc, *name, ".tplg",
		    &sc->tplg_blob);
		if (error != ENOENT || index + 1 == count)
			return (error);
		device_printf(sc->dev, "topology '%s' not found; trying '%s'\n",
		    candidates[index], candidates[index + 1]);
	}
	return (ENOENT);
}

int
sof_dsp_init(struct sof_softc *sc, const char *fw_override,
    const char *tplg_override)
{
	const char *fw_name, *tplg_name;
	size_t cpd_off, payload_len;
	uint32_t gcap, ppctl;
	bool tplg_manual;
	int err;

	sc->nhlt_dmic_channels = sof_nhlt_detect_dmic_channels(sc);
	tplg_manual = (tplg_override != NULL && tplg_override[0] != '\0') ||
	    testenv("hw.snd_intel_sof.tplg");
	fw_name = (fw_override != NULL && fw_override[0] != '\0') ?
	    fw_override : sc->chip->default_fw;
	tplg_name = sof_nhlt_topology_name(sc, tplg_override, tplg_manual);

	gcap = sof_hda_read4(sc, SOF_HDA_GCAP);
	ppctl = sof_hda_read4(sc, SOF_HDA_PPCTL);
	SOF_INFO(sc, "BAR0 probe: GCAP=0x%08x PPCTL=0x%08x (target fw=%s, tplg=%s)\n",
	    gcap, ppctl, fw_name, tplg_name);

	if (gcap == UINT32_MAX) {
		device_printf(sc->dev, "invalid BAR0 read (0xffffffff)\n");
		return (EIO);
	}

	err = sof_load_blob(sc, fw_name, ".ri", &sc->fw_blob);
	if (err != 0) {
		device_printf(sc->dev, "firmware '%s' load failed: %d\n", fw_name, err);
		return (err);
	}
	cpd_off = sof_find_cpd_offset(sc->fw_blob.data, sc->fw_blob.size);
	payload_len = sc->fw_blob.size - cpd_off;
	SOF_INFO(sc, "loaded firmware '%s' (%zu bytes, cpd_off=0x%zx, payload=%zu bytes)\n",
	    fw_name, sc->fw_blob.size, cpd_off, payload_len);

	if (payload_len == 0 || payload_len > UINT32_MAX) {
		device_printf(sc->dev, "invalid firmware payload size %zu\n",
		    payload_len);
		err = EINVAL;
		goto fail;
	}

	err = sof_load_topology(sc, &tplg_name, tplg_manual);
	if (err != 0) {
		device_printf(sc->dev, "topology '%s' load failed: %d\n", tplg_name, err);
		goto fail;
	}
	SOF_INFO(sc, "loaded topology '%s' (%zu bytes)\n",
	    tplg_name, sc->tplg_blob.size);

	err = sof_dma_alloc(sc, payload_len);
	if (err != 0) {
		device_printf(sc->dev, "DMA allocation failed: %d\n", err);
		goto fail;
	}
	err = sof_hda_capture_dma_alloc(sc);
	if (err != 0)
		device_printf(sc->dev, "optional HDA capture DMA allocation failed: %d\n",
		    err);

	err = sof_boot_cavs_dsp(sc, cpd_off, payload_len);
	if (err != 0)
		goto fail;

	sc->dsp_ready = true;

	err = sc->ipc_ops->tplg_init(sc);
	if (err != 0) {
		device_printf(sc->dev, "topology setup failed: %d\n", err);
		goto fail;
	}
	if (sc->ipc_version == SOF_IPC_V4)
		return (0);

	err = sof_start_cyclic_capture(sc);
	if (err != 0)
		goto fail;

	if (sc->play_pipe_ready) {
		err = sof_start_silent_playback(sc, true);
		if (err != 0)
			device_printf(sc->dev, "silent playback setup failed: %d\n", err);
		sof_stop_silent_playback(sc);
	}

	return (0);

fail:
	sof_dsp_fini(sc);
	return (err);
}

int
sof_dsp_suspend(struct sof_softc *sc)
{
	uint32_t val;

	sof_stop_silent_playback(sc);
	sof_stop_cyclic_capture(sc);
	sof_dsp_hda_capture_stop(sc);
	sc->ipc_ops->tplg_fini(sc);
	if (sc->play_dma_kva != NULL) {
		memset(sof_dsp_playback_buffer(sc), 0, SOF_PLAYBACK_RING_SIZE);
		bus_dmamap_sync(sc->play_dma_tag, sc->play_dma_map,
		    BUS_DMASYNC_PREWRITE);
	}
	sc->restore_master_volume = sc->codec.volume_available;
	sof_hda_codec_fini(sc);
	if (sc->codec.initialized)
		return (EBUSY);
	if (sc->dsp_res != NULL && sc->dsp_ready) {
		val = sof_dsp_read4(sc, SOF_DSP_ADSPCS);
		if (val == UINT32_MAX)
			return (EIO);
		sof_dsp_write4(sc, SOF_DSP_ADSPCS,
		    (val | SOF_DSP_ADSPCS_CSTALL(0) | SOF_DSP_ADSPCS_CRST(0)) &
		    ~SOF_DSP_ADSPCS_SPA(0));
	}
	sc->dsp_ready = false;
	sc->dmic_pipe_ready = false;
	sc->play_pipe_ready = false;
	return (0);
}

int
sof_dsp_resume(struct sof_softc *sc)
{
	size_t cpd_off, payload_len;
	unsigned actual_left, actual_right;
	int err;

	if (sc->fw_blob.data == NULL || sc->tplg_blob.data == NULL || sc->dma_kva == NULL)
		return (EINVAL);
	cpd_off = sof_find_cpd_offset(sc->fw_blob.data, sc->fw_blob.size);
	payload_len = sc->fw_blob.size - cpd_off;
	if (payload_len == 0 || payload_len > UINT32_MAX ||
	    payload_len > sc->dma_cap_bdl_off)
		return (EINVAL);
	err = sof_boot_cavs_dsp(sc, cpd_off, payload_len);
	if (err != 0)
		return (err);
	sc->dsp_ready = true;
	err = sc->ipc_ops->tplg_init(sc);
	if (err != 0)
		goto fail;
	err = sof_start_cyclic_capture(sc);
	if (err != 0)
		goto fail;
	err = sof_hda_codec_init(sc);
	if (err != 0)
		goto fail;
	err = sof_hda_codec_probe(sc);
	if (err <= 0) {
		err = ENXIO;
		goto fail;
	}
	sof_dsp_hda_capture_diagnostic(sc);
	if (sc->restore_master_volume && !sc->codec.volume_available) {
		err = ENXIO;
		goto fail;
	}
	if (sc->codec.volume_available) {
		err = sof_hda_codec_set_volume(sc, sc->saved_vol_left,
		    sc->saved_vol_right, &actual_left, &actual_right);
		if (err != 0)
			goto fail;
	}
	return (0);

fail:
	device_printf(sc->dev, "resume reinitialization failed: %d\n", err);
	(void)sof_dsp_suspend(sc);
	return (err);
}

void
sof_dsp_fini(struct sof_softc *sc)
{
	uint32_t v;

	if (sc->ipc_version == SOF_IPC_V4 && sc->ipc_ops != NULL)
		sc->ipc_ops->tplg_fini(sc);
	sof_stop_silent_playback(sc);
	sof_stop_cyclic_capture(sc);
	sof_dsp_hda_capture_stop(sc);
	if (sc->ipc_version != SOF_IPC_V4 && sc->ipc_ops != NULL)
		sc->ipc_ops->tplg_fini(sc);

	mtx_lock(&sc->ipc_mtx);
	atomic_store_rel_int(&sc->ipc4_irq_armed, 0);
	if (sc->ipc_version == SOF_IPC_V4 && sc->dsp_res != NULL &&
	    sc->ipc4_core_powered) {
		sof_dsp_write4(sc, SOF_IPC4_ADSPIC,
		    sof_dsp_read4(sc, SOF_IPC4_ADSPIC) & ~1U);
		sof_dsp_write4(sc, SOF_IPC4_HIPCCTL,
		    sof_dsp_read4(sc, SOF_IPC4_HIPCCTL) & ~SOF_IPC4_IRQ_BITS);
		sof_hda_write4(sc, SOF_HDA_PPCTL,
		    sof_hda_read4(sc, SOF_HDA_PPCTL) & ~(1U << 31));
	}
	mtx_unlock(&sc->ipc_mtx);
	if (sc->dsp_res != NULL && (sc->dsp_ready || sc->ipc4_core_powered)) {
		v = sof_dsp_read4(sc, SOF_DSP_ADSPCS);
		if (v != UINT32_MAX) {
			sof_dsp_write4(sc, SOF_DSP_ADSPCS,
			    (v | SOF_DSP_ADSPCS_CSTALL(0) |
			    SOF_DSP_ADSPCS_CRST(0)) & ~SOF_DSP_ADSPCS_SPA(0));
			if (sc->ipc4_core_powered && sof_wait_bits(sc->dsp_res,
			    SOF_DSP_ADSPCS, SOF_DSP_ADSPCS_CPA(0), 0,
			    SOF_TIMEOUT_SHORT_US) != 0) {
				device_printf(sc->dev, "IPC4 DSP power-down timed out; disabling bus mastering\n");
				pci_disable_busmaster(sc->dev);
			}
		} else if (sc->ipc4_core_powered) {
			device_printf(sc->dev, "IPC4 DSP control unavailable; disabling bus mastering\n");
			pci_disable_busmaster(sc->dev);
		}
	}
	sc->ipc4_core_powered = false;

	sof_playback_dma_free(sc);
	sof_hda_capture_dma_free(sc);
	sof_dma_free(sc);

	sof_release_blob(&sc->tplg_blob);
	sof_release_blob(&sc->fw_blob);
	sc->dsp_ready = false;
}

uint32_t
sof_dsp_capture_rawpos(struct sof_softc *sc)
{
	uint32_t lpib, pos_lo;
	bus_size_t sbox;

	if (!sc->dmic_streaming)
		return (0);

	bus_dmamap_sync(sc->dma_tag, sc->dma_map, BUS_DMASYNC_POSTREAD);
	if (sc->dmic_posn_off != 0) {
		sbox = sc->ipc_debug_off + sc->dmic_posn_off;
		if (sbox + sizeof(struct sof_ipc_stream_posn) <= rman_get_size(sc->dsp_res)) {
			pos_lo = sof_dsp_read4(sc, sbox + offsetof(struct sof_ipc_stream_posn, host_posn));
			if (pos_lo != 0 && pos_lo != UINT32_MAX)
				return (pos_lo % SOF_DMA_AUDIO_SIZE);
		}
	}
	lpib = sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_LPIB);
	if (lpib == UINT32_MAX)
		return (0);
	return (lpib % SOF_DMA_AUDIO_SIZE);
}

void
sof_dsp_dump_playback_trace(struct sof_softc *sc)
{
	bus_size_t toff;
	for (toff = 0xe0000; toff < 0xe0400; toff += 16) {
		uint32_t w0 = sof_dsp_read4(sc, toff);
		uint32_t w1 = sof_dsp_read4(sc, toff + 4);
		uint32_t w2 = sof_dsp_read4(sc, toff + 8);
		uint32_t w3 = sof_dsp_read4(sc, toff + 12);
		if (w0 != 0 || w1 != 0 || w2 != 0 || w3 != 0)
			SOF_DBG(sc, "win3[0x%zx]: %08x %08x %08x %08x\n",
			    toff - 0xe0000, w0, w1, w2, w3);
	}
}

void
sof_dsp_dump_trace_window(struct sof_softc *sc)
{
	bus_size_t off;
	uint32_t w0, w1, w2, w3;

	for (off = 0xe0000; off < 0xe0400; off += 16) {
		w0 = sof_dsp_read4(sc, off);
		w1 = sof_dsp_read4(sc, off + 4);
		w2 = sof_dsp_read4(sc, off + 8);
		w3 = sof_dsp_read4(sc, off + 12);
		if (w0 != 0 || w1 != 0 || w2 != 0 || w3 != 0)
			SOF_DBG(sc, "win3[0x%zx]: %08x %08x %08x %08x\n",
			    off - 0xe0000, w0, w1, w2, w3);
	}
}

int
sof_start_ipc4_playback_host(struct sof_softc *sc)
{
	struct sof_bdl_entry *bdl;
	uint64_t bdl_paddr;
	uint32_t ctl, ppctl, index;
	int error;

	if (sc->play_dma_tag == NULL) {
		error = sof_playback_dma_alloc(sc);
		if (error != 0)
			return (error);
	}
	sof_stop_stream(sc, SOF_HDA_SD7_BASE);
	ctl = sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    (ctl & ~SOF_HDA_SD_CTL_RUN) | SOF_HDA_SD_CTL_RST);
	error = sof_wait_bits(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, SOF_HDA_SD_CTL_RST, SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		return (error);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    ctl & ~(SOF_HDA_SD_CTL_RST | SOF_HDA_SD_CTL_RUN));
	error = sof_wait_bits(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, 0, SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		return (error);
	bus_write_1(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_STS,
	    SOF_HDA_SD_STS_MASK);
	ppctl = sof_hda_read4(sc, SOF_HDA_PPCTL);
	sc->play_host_proc_saved = true;
	sc->play_host_proc_was_set =
	    (ppctl & SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD7_IDX)) != 0;
	sof_hda_write4(sc, SOF_HDA_PPCTL, ppctl | SOF_HDA_PPCTL_GPROCEN |
	    SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD7_IDX));
	bdl = (struct sof_bdl_entry *)((uint8_t *)sc->play_dma_kva +
	    SOF_PLAYBACK_BDL_OFF);
	for (index = 0; index < SOF_PLAYBACK_RING_SIZE / PAGE_SIZE; index++) {
		bdl[index].addr = htole64(sc->play_dma_paddr +
		    SOF_PLAYBACK_AUDIO_OFF + index * PAGE_SIZE);
		bdl[index].len = htole32(PAGE_SIZE);
		bdl[index].ioc = 0;
	}
	bdl_paddr = sc->play_dma_paddr + SOF_PLAYBACK_BDL_OFF;
	ctl = (SOF_PLAYBACK_HOST_STREAM_TAG << SOF_HDA_SD_TAG_SHIFT) |
	    SOF_HDA_SD_CTL_IOCE | SOF_HDA_SD_CTL_FEIE | SOF_HDA_SD_CTL_DEIE;
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL, ctl);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CBL,
	    SOF_PLAYBACK_RING_SIZE);
	bus_write_2(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_LVI,
	    SOF_PLAYBACK_RING_SIZE / PAGE_SIZE - 1);
	bus_write_2(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_FMT,
	    SOF_HDA_FMT_BASE_48KHZ | SOF_HDA_FMT_BITS_32 |
	    SOF_HDA_FMT_CHAN(SOF_DEFAULT_CHANNELS));
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_BDLPL,
	    (uint32_t)bdl_paddr);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_BDLPU,
	    (uint32_t)(bdl_paddr >> 32));
	sof_hda_write4(sc, SOF_HDA_SPIBCTL,
	    sof_hda_read4(sc, SOF_HDA_SPIBCTL) &
	    ~SOF_HDA_SD_STREAM_BIT(SOF_HDA_SD7_IDX));
	bus_dmamap_sync(sc->play_dma_tag, sc->play_dma_map, BUS_DMASYNC_PREWRITE);
	sof_hda_write4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    ctl | SOF_HDA_SD_CTL_RUN);
	error = sof_wait_bits(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RUN, SOF_HDA_SD_CTL_RUN, SOF_TIMEOUT_SHORT_US);
	SOF_DBG(sc, "IPC4 SD7 CTL=0x%08x FMT=0x%04x LPIB=%u BDL=0x%jx error=%d\n",
	    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL),
	    bus_read_2(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_FMT),
	    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB),
	    (uintmax_t)bdl_paddr, error);
	return (error);
}

int
sof_prepare_ipc4_playback_link(struct sof_softc *sc)
{
	return (sof_prepare_playback_link(sc));
}

int
sof_start_ipc4_playback_link(struct sof_softc *sc)
{
	uint32_t ctl;
	int error;

	if (sc->play_link_stream_off == 0)
		return (ENXIO);
	ctl = sof_hda_read4(sc, sc->play_link_stream_off);
	sof_hda_write4(sc, sc->play_link_stream_off, ctl | SOF_HDA_SD_CTL_RUN);
	error = sof_wait_bits(sc->hda_res, sc->play_link_stream_off,
	    SOF_HDA_SD_CTL_RUN, SOF_HDA_SD_CTL_RUN, SOF_TIMEOUT_SHORT_US);
	SOF_DBG(sc, "IPC4 PPLC CTL=0x%08x FMT=0x%04x LLP=0x%08x%08x error=%d\n",
	    sof_hda_read4(sc, sc->play_link_stream_off),
	    bus_read_2(sc->hda_res, sc->play_link_stream_off + 4),
	    sof_hda_read4(sc, sc->play_link_stream_off + 12),
	    sof_hda_read4(sc, sc->play_link_stream_off + 8), error);
	return (error);
}

static int
sof_ipc4_capture_setup_stream(struct sof_softc *sc, bus_size_t base,
	uint32_t tag, struct sof_bdl_entry *bdl, bus_addr_t bdl_paddr,
	bus_addr_t audio_paddr, uint16_t format)
{
	uint32_t ctl, index;
	int error;

	sof_stop_stream(sc, base);
	ctl = sof_hda_read4(sc, base + SOF_HDA_SD_CTL);
	if (ctl == UINT32_MAX)
		return (EIO);
	sof_hda_write4(sc, base + SOF_HDA_SD_CTL,
	    (ctl & ~SOF_HDA_SD_CTL_RUN) | SOF_HDA_SD_CTL_RST);
	error = sof_wait_bits(sc->hda_res, base + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, SOF_HDA_SD_CTL_RST, SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		return (error);
	sof_hda_write4(sc, base + SOF_HDA_SD_CTL,
	    ctl & ~(SOF_HDA_SD_CTL_RUN | SOF_HDA_SD_CTL_RST));
	error = sof_wait_bits(sc->hda_res, base + SOF_HDA_SD_CTL,
	    SOF_HDA_SD_CTL_RST, 0, SOF_TIMEOUT_SHORT_US);
	if (error != 0)
		return (error);
	bus_write_1(sc->hda_res, base + SOF_HDA_SD_STS, SOF_HDA_SD_STS_MASK);
	for (index = 0; index < SOF_HDA_BDL_PERIODS; index++) {
		bdl[index].addr = htole64((uint64_t)(audio_paddr +
		    (bus_addr_t)index * PAGE_SIZE));
		bdl[index].len = htole32(PAGE_SIZE);
		bdl[index].ioc = htole32(1);
	}
	sof_hda_write4(sc, base + SOF_HDA_SD_CTL,
	    (tag << SOF_HDA_SD_TAG_SHIFT) | SOF_HDA_SD_CTL_IOCE |
	    SOF_HDA_SD_CTL_FEIE | SOF_HDA_SD_CTL_DEIE);
	sof_hda_write4(sc, base + SOF_HDA_SD_CBL, SOF_DMA_AUDIO_SIZE);
	bus_write_2(sc->hda_res, base + SOF_HDA_SD_LVI,
	    SOF_HDA_BDL_PERIODS - 1);
	bus_write_2(sc->hda_res, base + SOF_HDA_SD_FMT, format);
	sof_hda_write4(sc, base + SOF_HDA_SD_BDLPL, (uint32_t)bdl_paddr);
	sof_hda_write4(sc, base + SOF_HDA_SD_BDLPU,
	    (uint32_t)(bdl_paddr >> 32));
	return (0);
}

int
sof_dsp_ipc4_capture_prepare(struct sof_softc *sc)
{
	bus_size_t pp, link, bar_size;
	uint32_t gcap, streams, inputs, ctl;
	struct sof_bdl_entry *dmic_bdl;
	uint16_t dmic_fmt, hda_fmt;
	int error;

	if (sc->dma_kva == NULL || sc->hda_cap_dma_kva == NULL ||
	    sc->rec_hda_buf == NULL || sc->nhlt_dmic_config_size == 0 ||
	    (sc->nhlt_dmic_config_size & 3U) != 0 ||
	    sc->nhlt_dmic_config_size > 4016 || sc->nhlt_dmic_channels != 2)
		return (ENXIO);
	bar_size = rman_get_size(sc->hda_res);
	pp = SOF_HDA_PPCTL - 4;
	gcap = sof_hda_read4(sc, SOF_HDA_GCAP);
	inputs = (gcap >> 8) & 0x0fU;
	streams = inputs + ((gcap >> 12) & 0x0fU);
	link = pp + 0x10 + 0x10 * streams +
	    0x10 * SOF_HDA_CAPTURE_LINK_INDEX;
	if (gcap == UINT32_MAX || inputs <= SOF_HDA_CAPTURE_LINK_INDEX ||
	    link + 0x10 > bar_size)
		return (ENXIO);
	dmic_bdl = (struct sof_bdl_entry *)((uint8_t *)sc->dma_kva +
	    sc->dma_cap_bdl_off + 1024);
	dmic_fmt = SOF_HDA_FMT_BASE_48KHZ | SOF_HDA_FMT_BITS_32 |
	    SOF_HDA_FMT_CHAN(sc->nhlt_dmic_channels);
	hda_fmt = SOF_HDA_FMT_BASE_48KHZ | SOF_HDA_FMT_BITS_32 |
	    SOF_HDA_FMT_CHAN(SOF_DEFAULT_CHANNELS);
	memset((uint8_t *)sc->dma_kva + sc->dma_cap_bdl_off, 0,
	    SOF_DMA_BDL_SIZE);
	error = sof_ipc4_capture_setup_stream(sc, SOF_HDA_SD0_BASE,
	    SOF_CAPTURE_STREAM_TAG, dmic_bdl,
	    sc->dma_paddr + sc->dma_cap_bdl_off + 1024,
	    sc->dma_paddr + sc->dma_audio_off, dmic_fmt);
	if (error != 0)
		return (error);
	error = sof_ipc4_capture_setup_stream(sc, SOF_HDA_SD1_BASE,
	    SOF_HDA_CAPTURE_HOST_TAG, sc->rec_hda_bdl,
	    sc->hda_cap_dma_paddr + 1024, sc->rec_hda_phys, hda_fmt);
	if (error != 0)
		goto fail;
	ctl = sof_hda_read4(sc, link);
	if (ctl == UINT32_MAX || (ctl & SOF_HDA_SD_CTL_RUN) != 0) {
		error = EBUSY;
		goto fail;
	}
	sof_hda_write4(sc, link, (ctl & ~(SOF_HDA_SD_CTL_RUN |
	    SOF_HDA_SD_CTL_RST | (0x0fU << SOF_HDA_SD_TAG_SHIFT))) |
	    (SOF_HDA_CAPTURE_STREAM_TAG << SOF_HDA_SD_TAG_SHIFT));
	bus_write_2(sc->hda_res, link + 4,
	    SOF_HDA_FMT_BITS_24 | SOF_HDA_FMT_CHAN(SOF_DEFAULT_CHANNELS));
	sc->ipc4_capture_pp_saved = sof_hda_read4(sc, SOF_HDA_PPCTL);
	sof_hda_write4(sc, SOF_HDA_PPCTL, sc->ipc4_capture_pp_saved |
	    SOF_HDA_PPCTL_GPROCEN | SOF_HDA_SD_STREAM_BIT(0) |
	    SOF_HDA_SD_STREAM_BIT(1) | SOF_HDA_SD_STREAM_BIT(SOF_HDA_CAPTURE_LINK_INDEX));
	sof_hda_write4(sc, SOF_HDA_SPIBCTL,
	    sof_hda_read4(sc, SOF_HDA_SPIBCTL) &
	    ~(SOF_HDA_SD_STREAM_BIT(0) | SOF_HDA_SD_STREAM_BIT(1)));
	sof_hda_write4(sc, SOF_HDA_INTSTS,
	    SOF_HDA_SD_STREAM_BIT(0) | SOF_HDA_SD_STREAM_BIT(1));
	sc->ipc4_capture_intctl_saved = sof_hda_read4(sc, SOF_HDA_INTCTL);
	sof_hda_write4(sc, SOF_HDA_INTCTL, sc->suspended ? 0 :
	    sc->ipc4_capture_intctl_saved | SOF_HDA_INTCTL_GIE |
	    SOF_HDA_SD_STREAM_BIT(0) | SOF_HDA_SD_STREAM_BIT(1));
	bus_dmamap_sync(sc->dma_tag, sc->dma_map,
	    BUS_DMASYNC_PREREAD | BUS_DMASYNC_PREWRITE);
	bus_dmamap_sync(sc->hda_cap_dma_tag, sc->hda_cap_dma_map,
	    BUS_DMASYNC_PREREAD | BUS_DMASYNC_PREWRITE);
	sc->ipc4_capture_link_off = link;
	sc->ipc4_capture_dma_prepared = true;
	return (0);
fail:
	sof_stop_stream(sc, SOF_HDA_SD0_BASE);
	sof_stop_stream(sc, SOF_HDA_SD1_BASE);
	return (error);
}

int
sof_dsp_ipc4_capture_start_hosts(struct sof_softc *sc)
{
	bus_size_t bases[] = { SOF_HDA_SD0_BASE, SOF_HDA_SD1_BASE };
	unsigned i;
	int error;

	if (!sc->ipc4_capture_dma_prepared)
		return (EINVAL);
	for (i = 0; i < nitems(bases); i++) {
		uint32_t ctl = sof_hda_read4(sc, bases[i] + SOF_HDA_SD_CTL);
		sof_hda_write4(sc, bases[i] + SOF_HDA_SD_CTL,
		    ctl | SOF_HDA_SD_CTL_RUN);
		error = sof_wait_bits(sc->hda_res, bases[i] + SOF_HDA_SD_CTL,
		    SOF_HDA_SD_CTL_RUN, SOF_HDA_SD_CTL_RUN,
		    SOF_TIMEOUT_SHORT_US);
		if (error != 0) {
			sof_dsp_ipc4_capture_stop(sc);
			return (error);
		}
	}
	sc->ipc4_capture_dmic_running = true;
	sc->ipc4_capture_hda_running = true;
	return (0);
}

int
sof_start_ipc4_hda_capture(struct sof_softc *sc)
{
	uint32_t ctl;
	int error;

	if (!sc->ipc4_capture_dma_prepared || sc->ipc4_capture_link_off == 0)
		return (EINVAL);
	ctl = sof_hda_read4(sc, sc->ipc4_capture_link_off);
	sof_hda_write4(sc, sc->ipc4_capture_link_off,
	    ctl | SOF_HDA_SD_CTL_RUN);
	error = sof_wait_bits(sc->hda_res, sc->ipc4_capture_link_off,
	    SOF_HDA_SD_CTL_RUN, SOF_HDA_SD_CTL_RUN, SOF_TIMEOUT_SHORT_US);
	SOF_INFO(sc, "IPC4 HDA capture SD1 LPIB=%u PPLC=0x%zx CTL=0x%08x "
	    "FMT=0x%04x LLP=%u error=%d\n",
	    sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_LPIB),
	    sc->ipc4_capture_link_off,
	    sof_hda_read4(sc, sc->ipc4_capture_link_off),
	    bus_read_2(sc->hda_res, sc->ipc4_capture_link_off + 4),
	    sof_hda_read4(sc, sc->ipc4_capture_link_off + 8), error);
	return (error);
}

void
sof_stop_ipc4_hda_capture(struct sof_softc *sc)
{
	uint32_t ctl;

	if (sc->hda_res == NULL)
		return;
	if (sc->ipc4_capture_link_off != 0) {
		ctl = sof_hda_read4(sc, sc->ipc4_capture_link_off);
		sof_hda_write4(sc, sc->ipc4_capture_link_off,
		    ctl & ~SOF_HDA_SD_CTL_RUN);
		(void)sof_wait_bits(sc->hda_res, sc->ipc4_capture_link_off,
		    SOF_HDA_SD_CTL_RUN, 0, SOF_TIMEOUT_SHORT_US);
	}
	sof_stop_stream(sc, SOF_HDA_SD1_BASE);
}

void
sof_dsp_ipc4_capture_stop(struct sof_softc *sc)
{
	uint32_t ctl, mask;

	if (sc->hda_res != NULL) {
		sof_stop_stream(sc, SOF_HDA_SD0_BASE);
	}
	sof_stop_ipc4_hda_capture(sc);
	if (sc->ipc4_capture_dma_prepared) {
		mask = SOF_HDA_SD_STREAM_BIT(0) | SOF_HDA_SD_STREAM_BIT(1) |
		    SOF_HDA_SD_STREAM_BIT(SOF_HDA_CAPTURE_LINK_INDEX);
		ctl = sof_hda_read4(sc, SOF_HDA_PPCTL);
		sof_hda_write4(sc, SOF_HDA_PPCTL,
		    (ctl & ~mask) | (sc->ipc4_capture_pp_saved & mask));
		mask = SOF_HDA_INTCTL_GIE | SOF_HDA_SD_STREAM_BIT(0) |
		    SOF_HDA_SD_STREAM_BIT(1);
		ctl = sof_hda_read4(sc, SOF_HDA_INTCTL);
		sof_hda_write4(sc, SOF_HDA_INTCTL,
		    (ctl & ~mask) | (sc->ipc4_capture_intctl_saved & mask));
	}
	sc->ipc4_capture_dma_prepared = false;
	sc->ipc4_capture_dmic_running = false;
	sc->ipc4_capture_hda_running = false;
	sc->ipc4_capture_link_off = 0;
	sc->dmic_streaming = false;
	sc->hda_cap_ready = false;
}
