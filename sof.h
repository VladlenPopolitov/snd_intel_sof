/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Vladlen Popolitov
 */

#ifndef _SND_SOF_H_
#define _SND_SOF_H_

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/rman.h>
#include <sys/firmware.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>
#include <dev/sound/pcm/sound.h>

#include <machine/bus.h>
#include <machine/atomic.h>
#include <machine/resource.h>

#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>

#ifndef BIT
#define BIT(x)			(1U << (x))
#endif

#include <ipc/header.h>
#include <ipc/topology.h>
#include <ipc/stream.h>
#include <ipc/dai.h>

#define SND_INTEL_SOF_VERSION	"0.2.0"

extern int sof_debug;
extern int sof_codec_quirks;

enum sof_codec_quirk_stage {
	SOF_CODEC_QUIRK_PROBE,
	SOF_CODEC_QUIRK_JACK_UPDATE,
	SOF_CODEC_QUIRK_RESUME
};

struct sof_softc;
struct sof_codec_quirk {
	uint32_t codec_id;
	uint32_t subsys_id;
	const char *name;
	int (*apply)(struct sof_softc *, enum sof_codec_quirk_stage, bool);
};

#define SOF_INFO(sc, ...) do { \
	if (bootverbose || sof_debug >= 1) \
		device_printf((sc)->dev, __VA_ARGS__); \
} while (0)
#define SOF_DBG(sc, ...) do { \
	if (sof_debug >= 1) \
		device_printf((sc)->dev, __VA_ARGS__); \
} while (0)
#define SOF_TRACE(sc, ...) do { \
	if (sof_debug >= 2) \
		device_printf((sc)->dev, __VA_ARGS__); \
} while (0)

/* Supported Intel PCI Vendor / Device IDs */
#define PCI_VENDOR_INTEL		0x8086
#define PCI_DEVICE_INTEL_CML_LP		0x02c8	/* 10th Gen Comet Lake-LP */
#define PCI_DEVICE_INTEL_CML_H		0x06c8	/* 10th Gen Comet Lake-H */
#define PCI_DEVICE_INTEL_ICL_LP		0x34c8	/* 10th Gen Ice Lake-LP */
#define PCI_DEVICE_INTEL_JSL			0x4dc8	/* 11th Gen Jasper Lake */
#define PCI_DEVICE_INTEL_TGL_LP		0xa0c8	/* 11th Gen Tiger Lake-LP */
#define PCI_DEVICE_INTEL_TGL_H		0x43c8	/* 11th Gen Tiger Lake-H */
#define PCI_DEVICE_INTEL_ADL_P		0x51c8	/* 12th Gen Alder Lake-P */
#define PCI_DEVICE_INTEL_ADL_M		0x51cc	/* 12th Gen Alder Lake-M */
#define PCI_DEVICE_INTEL_ADL_N		0x54c8	/* 12th Gen Alder Lake-N */
#define PCI_DEVICE_INTEL_RPL_P		0x51ca	/* 13th Gen Raptor Lake-P */
#define PCI_DEVICE_INTEL_RPL_S		0x7a50	/* 13th/14th Gen Raptor Lake-S */
#define PCI_DEVICE_INTEL_MTL		0x7e28	/* Meteor Lake, ACE 1.0 */
#define PCI_DEVICE_INTEL_ARL_S		0x7728	/* Arrow Lake-S, ACE 1.0 */
#define PCI_DEVICE_INTEL_ARL		0xae28	/* Arrow Lake, community-reported ID */
#define PCI_DEVICE_INTEL_LNL		0xa828	/* Lunar Lake, ACE 2.0 */
#define PCI_DEVICE_INTEL_PTL		0xe428	/* Panther Lake, ACE 3.0 */

/* PCI BARs & Power/Clock Config Registers */
#define SOF_HDA_BAR			PCIR_BAR(0)
#define SOF_DSP_BAR			PCIR_BAR(4)
#define SOF_PCI_PGCTL			0x44
#define SOF_PCI_CGCTL			0x48

/* Key HDA / PPCTL / SPIB / D0i3 Registers (BAR0) */
#define SOF_HDA_GCAP			0x00
#define SOF_HDA_GCTL			0x08
#define SOF_HDA_GCTL_CRST		(1U << 0)
#define SOF_HDA_STATESTS		0x0e
#define SOF_HDA_INTCTL			0x20
#define SOF_HDA_INTSTS			0x24
#define SOF_HDA_INTCTL_GIE		(1U << 31)
#define SOF_HDA_INTCTL_CIE		(1U << 30)
#define SOF_HDA_PPCTL			0x804
#define SOF_HDA_PPCTL_GPROCEN		(1U << 30)
#define SOF_HDA_EM2			0x1030
#define SOF_HDA_EM2_L1SEN		(1U << 13)
#define SOF_HDA_LTRP			0x1048
#define SOF_HDA_D0I3C			0x104a
#define SOF_HDA_D0I3C_CIP		(1U << 0)
#define SOF_HDA_D0I3C_I3		(1U << 2)

/* HDA Stream Descriptors (BAR0) */
#define SOF_HDA_SD0_BASE		0x80
#define SOF_HDA_SD1_BASE		0xa0
#define SOF_HDA_SD7_BASE		0x160
#define SOF_HDA_SD_CTL			0x00
#define SOF_HDA_SD_STS			0x03
#define SOF_HDA_SD_LPIB			0x04
#define SOF_HDA_SD_CBL			0x08
#define SOF_HDA_SD_LVI			0x0c
#define SOF_HDA_SD_FMT			0x12
#define SOF_HDA_SD_BDLPL		0x18
#define SOF_HDA_SD_BDLPU		0x1c
#define SOF_HDA_SD_CTL_RST		(1U << 0)
#define SOF_HDA_SD_CTL_RUN		(1U << 1)
#define SOF_HDA_SD_CTL_IOCE		(1U << 2)
#define SOF_HDA_SD_CTL_FEIE		(1U << 3)
#define SOF_HDA_SD_CTL_DEIE		(1U << 4)
#define SOF_HDA_SD_STS_MASK		0x1c

#define SOF_HDA_SPIBCTL			0x704
#define SOF_HDA_SPIB(n)			(0x708 + 8 * (n))

/* Key cAVS 2.5 DSP Registers (BAR4) */
#define SOF_DSP_ADSPCS			0x04
#define SOF_DSP_ADSPCS_CRST(x)		(1U << (x))
#define SOF_DSP_ADSPCS_CSTALL(x)	(1U << ((x) + 8))
#define SOF_DSP_ADSPCS_SPA(x)		(1U << ((x) + 16))
#define SOF_DSP_ADSPCS_CPA(x)		(1U << ((x) + 24))

#define SOF_DSP_HIPCTDR			0xc0
#define SOF_DSP_HIPCTDA			0xc4
#define SOF_DSP_HIPCIDR			0xd0
#define SOF_DSP_HIPCIDA			0xd4
#define SOF_DSP_IPC_BUSY		(1U << 31)
#define SOF_DSP_IPC_DONE		(1U << 31)

#define SOF_DSP_ROM_STATUS		0x80000

/* SOF IPC3 Boot Constants */
#define SOF_IPC_ABI_MAJOR_SHIFT		24
#define SOF_IPC_ABI_MAJOR_V3		3U
#define SOF_IPC_FW_READY_SIZE		108U

/* Audio Stream & DMA Geometry Constants */
#define SOF_DEFAULT_SAMPLE_RATE		48000U
#define SOF_DEFAULT_SAMPLE_BITS		32U
#define SOF_DEFAULT_CHANNELS		2U
#define SOF_RING_PERIODS		48U

#define SOF_DMA_BDL_SIZE		PAGE_SIZE
#define SOF_DMA_AUDIO_SIZE		(192U * 1024U)
#define SOF_HDA_BDL_PERIODS		(SOF_DMA_AUDIO_SIZE / PAGE_SIZE)
#define SOF_HDA_CAPTURE_MAX_WIDGETS	16U


struct sof_bdl_entry {
	uint64_t	addr;
	uint32_t	len;
	uint32_t	ioc;
} __packed;

enum sof_dsp_gen {
	SOF_GEN_CAVS = 0,
	SOF_GEN_ACE1,
	SOF_GEN_ACE2,
	SOF_GEN_ACE3
};

enum sof_ipc_version {
	SOF_IPC_AUTO = 0,
	SOF_IPC_V3 = 3,
	SOF_IPC_V4 = 4
};

struct sof_chip_info {
	uint16_t	device_id;
	enum sof_dsp_gen	generation;
	enum sof_ipc_version	default_ipc;
	const char	*desc;
	const char	*default_fw;
	const char	*default_tplg;
	bus_size_t	boot_outbox_hint;
	bus_size_t	sram_win_start;
	bus_size_t	sram_win_end;
};

struct sof_hda_codec {
	bus_dma_tag_t	dma_tag;
	bus_dmamap_t	corb_map;
	bus_dmamap_t	rirb_map;
	bus_addr_t	corb_paddr;
	bus_addr_t	rirb_paddr;
	void		*corb_kva;
	void		*rirb_kva;
	uint16_t	corb_size;
	uint16_t	rirb_size;
	uint16_t	corb_wp;
	uint16_t	rirb_rp;
	bool		corb_loaded;
	bool		rirb_loaded;
	bool		initialized;
	bool		failed;
	bool		volume_available;
	uint8_t		volume_codec;
	uint8_t		volume_node;
	uint8_t		volume_steps;
	bool		volume_mute;
	bool		pin_mute_available;
	bool		pin_stereo;
	uint8_t		pin_node;
	bool		hp_available;
	bool		hp_plugged;
	bool		hp_amp_drive;
	uint8_t		hp_codec;
	uint8_t		hp_pin;
	uint8_t		hp_dac;
	bool		hp_mute_available;
	bool		hp_stereo;
	bool		hp_presence;
	bool		hp_unsol;
	bool		mic_available;
	volatile u_int	headset_mic_plugged;
	bool		mic_jack_known;
	bool		mic_auto_detected;
	uint8_t		mic_codec;
	uint8_t		mic_pin;
	uint8_t		mic_mixer;
	uint8_t		mic_adc;
	uint8_t		mic_adc_zero_step;
	uint8_t		mic_adc_max_step;
	uint32_t	mic_codec_id;
	uint32_t	mic_subsys_id;
	uint32_t	mic_coefficient;
	int		headset_mic_mode;
	bool		jack_pending;
	bool		jack_known;
	uint8_t		hp_volume_steps;
	bool		hp_volume_mute;
	uint8_t		master_left;
	uint8_t		master_right;
	uint8_t		pin_codec;
	uint8_t		route_selection[256];
	bool		route_selected[256];
	volatile u_int	rirb_overrun;
	struct task	jack_task;
	struct mtx	route_mtx;
	struct mtx	mtx;
};

struct sof_pcm_chan;
struct sof_softc;

struct sof_ipc_ops {
	int (*tplg_init)(struct sof_softc *sc);
	void (*tplg_fini)(struct sof_softc *sc);
	int (*set_capture_gain)(struct sof_softc *sc, unsigned left, unsigned right);
	int (*quirks)(struct sof_softc *sc);
};

extern const struct sof_ipc_ops sof_ipc3_ops;

struct sof_fw_blob {
	const void *data;
	size_t size;
	const struct firmware *kfw;
	void *buf;
};

struct sof_softc {
	struct snddev_info	snd;		/* Must be first for sound(4) */
	device_t		dev;
	struct mtx		mtx;
	struct mtx		ipc_mtx;
	struct cv		ipc4_cv;
	volatile u_int		ipc4_irq_armed;
	volatile u_int		ipc4_irq_count;
	bool			ipc4_in_flight;
	bool			ipc4_reply_done;
	bool			ipc4_poisoned;
	bool			ipc4_fw_ready;
	bool			ipc4_core_powered;
	uint32_t		ipc4_request_primary;
	uint32_t		ipc4_request_ext;
	uint32_t		ipc4_reply_primary;
	uint32_t		ipc4_reply_ext;
	int			ipc4_reply_error;
	size_t			ipc4_reply_size;
	uint8_t			ipc4_reply_data[4096];
	uint32_t		ipc4_reply_status;
	struct sof_ipc4_tplg	*ipc4_tplg;
	struct cv		quiesce_cv;
	struct sof_pcm_chan	*play_chan;
	struct sof_pcm_chan	*rec_chan;
	bool			capture_muted;
	unsigned int		active_ops;
	bool			suspended;
	bool			quiescing;
	bool			restore_master_volume;
	uint8_t			saved_vol_left;
	uint8_t			saved_vol_right;
	uint8_t			saved_mic_left;
	uint8_t			saved_mic_right;
	int			saved_headset_mic_mode;
	struct sysctl_ctx_list headset_sysctl_ctx;
	const struct sof_chip_info *chip;
	enum sof_ipc_version ipc_version;
	const struct sof_ipc_ops *ipc_ops;

	/* MMIO Resources */
	int			hda_rid;
	struct resource		*hda_res;
	int			dsp_rid;
	struct resource		*dsp_res;

	/* Interrupt Resource */
	int			irq_rid;
	struct resource		*irq_res;
	void			*irq_ih;
	uint32_t		hda_irq_count;
	struct sof_hda_codec	codec;

	/* Dynamically-sized Contiguous DMA Pool */
	bus_dma_tag_t		dma_tag;
	bus_dmamap_t		dma_map;
	void			*dma_kva;
	bus_addr_t		dma_paddr;
	size_t			dma_total_size;
	bus_size_t		dma_fw_off;
	bus_size_t		dma_cap_bdl_off;
	bus_size_t		dma_out_bdl_off;
	bus_size_t		dma_audio_off;
	bus_size_t		dma_pos_off;
	bus_dma_tag_t		hda_cap_dma_tag;
	bus_dmamap_t		hda_cap_dma_map;
	void			*hda_cap_dma_kva;
	bus_addr_t		hda_cap_dma_paddr;
	bool			hda_cap_dma_loaded;
	uint8_t			*rec_hda_buf;
	bus_addr_t		rec_hda_phys;
	struct sof_bdl_entry	*rec_hda_bdl;
	uint32_t		hda_cap_ids[SOF_HDA_CAPTURE_MAX_WIDGETS];
	bool			hda_cap_is_buffer[SOF_HDA_CAPTURE_MAX_WIDGETS];
	uint32_t		hda_cap_count;
	uint32_t		hda_cap_pipe_comp_id;
	uint32_t		hda_cap_pipe_id;
	uint32_t		hda_cap_host_comp_id;
	uint32_t		hda_cap_dai_comp_id;
	uint32_t		hda_in_pga_comp_id;
	bool			hda_cap_pipe_created;
	bool			hda_cap_dai_configured;
	bool			hda_cap_host_claimed;
	bool			hda_cap_pp_was_set;
	bool			hda_cap_link_pp_was_set;
	bool			hda_cap_pcm_prepared;
	bool			hda_cap_streaming;
	bool			hda_cap_ready;
	bus_size_t		hda_cap_link_off;
	uint32_t		hda_cap_posn_off;
	bus_dma_tag_t		play_dma_tag;
	bus_dmamap_t		play_dma_map;
	void			*play_dma_kva;
	bus_addr_t		play_dma_paddr;
	bool			play_dma_loaded;
	bus_size_t		play_link_stream_off;
	bus_size_t		play_link_idv_off;
	uint32_t		play_link_proc_bit;
	bool			play_link_proc_was_set;
	bool			play_link_idv_was_set;
	bool			play_host_proc_saved;
	bool			play_host_proc_was_set;
	bool			ipc4_capture_dma_prepared;
	bool			ipc4_capture_dmic_running;
	bool			ipc4_capture_hda_running;
	uint32_t		ipc4_capture_pp_saved;
	uint32_t		ipc4_capture_intctl_saved;
	bus_size_t		ipc4_capture_link_off;

	/* Firmware & Topology state */
	struct sof_fw_blob	fw_blob;
	struct sof_fw_blob	tplg_blob;
	uint8_t			nhlt_dmic_channels;
	uint8_t			nhlt_dmic_mask;
	uint8_t			nhlt_dmic_config[4016];
	size_t			nhlt_dmic_config_size;
	uint32_t		ipc_inbox_off;
	uint32_t		ipc_outbox_off;
	uint32_t		ipc_debug_off;
	uint32_t		dmic_posn_off;
	uint32_t		dmic_host_comp_id;
	uint32_t		dmic_pga_comp_id;
	int32_t			dmic_gain_min_db;
	uint32_t		dmic_gain_step_db;
	uint32_t		dmic_gain_steps;
	uint32_t		dmic_gain_max;
	uint32_t		dmic_pipe_id;
	uint32_t		play_host_comp_id;
	uint32_t		play_dai_comp_id;
	uint32_t		play_dai_index;
	uint32_t		play_pipe_id;
	bool			play_pipe_ready;
	bool			play_pcm_prepared;
	bool			play_streaming;

	uint32_t		dmic_dai_comp_id;
	uint32_t		dmic_dai_index;
	uint32_t		dmic_fifo_fs;
	uint32_t		dmic_fifo_bits;
	uint32_t		dmic_channels;
	bool			dmic_pipe_ready;
	bool			dmic_streaming;
	bool			dsp_ready;
	bool			pcm_registered;

	bus_size_t		play_stream_off;
	uint32_t		play_posn_offset;
};

/* MMIO helpers */
static inline uint32_t
sof_hda_read4(struct sof_softc *sc, bus_size_t off)
{
	return (bus_read_4(sc->hda_res, off));
}

static inline void
sof_hda_write4(struct sof_softc *sc, bus_size_t off, uint32_t val)
{
	bus_write_4(sc->hda_res, off, val);
}

static inline uint32_t
sof_dsp_read4(struct sof_softc *sc, bus_size_t off)
{
	return (bus_read_4(sc->dsp_res, off));
}

static inline void
sof_dsp_write4(struct sof_softc *sc, bus_size_t off, uint32_t val)
{
	bus_write_4(sc->dsp_res, off, val);
}

/* Layer 1: DSP, IPC3 & Topology lifecycle (sof_dsp.c & sof_ipc.c) */
uint8_t	sof_nhlt_detect_dmic_channels(struct sof_softc *sc);
int	sof_dsp_init(struct sof_softc *sc, const char *fw_override,
	    const char *tplg_override);
void	sof_dsp_fini(struct sof_softc *sc);
int	sof_ipc_tx(struct sof_softc *sc, const void *msg, size_t msg_len,
	    void *reply, size_t reply_len);
int	sof_ipc_set_dmic_gain(struct sof_softc *sc, unsigned left,
	    unsigned right);
int	sof_tplg_init(struct sof_softc *sc);
void	sof_hda_capture_graph_free(struct sof_softc *sc);
int	sof_dsp_hda_capture_start(struct sof_softc *sc);
void	sof_dsp_hda_capture_stop(struct sof_softc *sc);
void	sof_dsp_hda_capture_diagnostic(struct sof_softc *sc);
uint32_t sof_dsp_capture_rawpos(struct sof_softc *sc);
void	*sof_dsp_playback_buffer(struct sof_softc *sc);
int	sof_dsp_playback_start(struct sof_softc *sc);
void	sof_dsp_playback_stop(struct sof_softc *sc);
uint32_t sof_dsp_playback_rawpos(struct sof_softc *sc);

/* Layer 2: FreeBSD sound(4) PCM interface (sof_pcm.c) */
int	sof_pcm_attach(struct sof_softc *sc);
int	sof_pcm_detach(struct sof_softc *sc);
int	sof_pcm_suspend(struct sof_softc *sc);
int	sof_pcm_resume(struct sof_softc *sc);
int	sof_dsp_suspend(struct sof_softc *sc);
int	sof_dsp_resume(struct sof_softc *sc);

int	sof_hda_codec_init(struct sof_softc *sc);
void	sof_hda_codec_fini(struct sof_softc *sc);
int	sof_hda_codec_verb(struct sof_softc *sc, uint8_t codec_addr,
	    uint8_t nid, uint16_t verb, uint8_t payload, uint32_t *response);
int	sof_hda_codec_probe(struct sof_softc *sc);
int	sof_codec_quirk_run(struct sof_softc *sc, enum sof_codec_quirk_stage stage,
	    bool plugged);
int	sof_hda_codec_set_headset_mode(struct sof_softc *sc, int mode);
void	sof_hda_codec_set_mic_gain(struct sof_softc *sc, unsigned left,
	    unsigned right);
int	sof_hda_codec_set_volume(struct sof_softc *sc, unsigned left,
	    unsigned right, unsigned *actual_left, unsigned *actual_right);
int	sof_hda_codec_get_volume(struct sof_softc *sc, unsigned *left,
	    unsigned *right);
void	sof_dsp_dump_playback_trace(struct sof_softc *sc);
void	sof_dsp_dump_trace_window(struct sof_softc *sc);
int	sof_start_ipc4_playback_host(struct sof_softc *sc);
int	sof_prepare_ipc4_playback_link(struct sof_softc *sc);
int	sof_start_ipc4_playback_link(struct sof_softc *sc);
int	sof_dsp_ipc4_capture_prepare(struct sof_softc *sc);
int	sof_dsp_ipc4_capture_start_hosts(struct sof_softc *sc);
int	sof_start_ipc4_hda_capture(struct sof_softc *sc);
void	sof_stop_ipc4_hda_capture(struct sof_softc *sc);
void	sof_dsp_ipc4_capture_stop(struct sof_softc *sc);

#endif /* _SND_SOF_H_ */
