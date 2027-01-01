/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Vladlen Popolitov
 */

#include "sof.h"

/* ALSA / SOF Binary Topology Header Structures */
#define SND_SOC_TPLG_MAGIC		0x41536F43U	/* "ASoC" */
#define SND_SOC_TPLG_TYPE_DAPM_WIDGET	5
#define SND_SOC_TPLG_TYPE_DAPM_GRAPH	4
#define SND_SOC_TPLG_TYPE_MANIFEST	8
#define SND_SOC_TPLG_TYPE_DAI		10
#define SND_SOC_TPLG_TYPE_BE_DAI	11

#define SND_SOC_TPLG_DAPM_PGA		4
#define SND_SOC_TPLG_DAPM_MIXER		3
#define SND_SOC_TPLG_DAPM_DAI_OUT	5
#define SND_SOC_TPLG_DAPM_AIF_IN	11
#define SND_SOC_TPLG_DAPM_AIF_OUT	12	/* Capture stream to host */
#define SND_SOC_TPLG_DAPM_DAI_IN	14	/* Capture DAI from DMIC */
#define SND_SOC_TPLG_DAPM_DAI_LINK_OUT	13
#define SND_SOC_TPLG_DAPM_BUFFER	16
#define SND_SOC_TPLG_DAPM_SCHEDULER	17
#define SND_SOC_TPLG_DAPM_EFFECT	18
#define SND_SOC_TPLG_DAPM_MAX_ID	32

#define SND_SOC_TPLG_TUPLE_TYPE_UUID	0
#define SND_SOC_TPLG_TUPLE_TYPE_STRING	1
#define SND_SOC_TPLG_TUPLE_TYPE_BOOL	2
#define SND_SOC_TPLG_TUPLE_TYPE_BYTE	3
#define SND_SOC_TPLG_TUPLE_TYPE_WORD	4
#define SND_SOC_TPLG_TUPLE_TYPE_SHORT	5

/* SOF Topology Vendor Tokens */
#define SOF_TKN_BUF_SIZE			100
#define SOF_TKN_BUF_CAPS			101

#define SOF_TKN_DAI_TYPE			154
#define SOF_TKN_DAI_INDEX			155
#define SOF_TKN_DAI_DIRECTION			156

#define SOF_TKN_SCHED_PERIOD			200
#define SOF_TKN_SCHED_PRIORITY			201
#define SOF_TKN_SCHED_MIPS			202
#define SOF_TKN_SCHED_CORE			203
#define SOF_TKN_SCHED_FRAMES			204
#define SOF_TKN_SCHED_TIME_DOMAIN		205
#define SOF_TKN_SCHED_DYNAMIC_PIPELINE		206

#define SOF_TKN_COMP_PERIOD_SINK_COUNT		400
#define SOF_TKN_COMP_PERIOD_SOURCE_COUNT	401
#define SOF_TKN_COMP_FORMAT			402
#define SOF_TKN_COMP_CORE_ID			404
#define SOF_TKN_COMP_UUID			405

#define SOF_TKN_INTEL_DMIC_DRIVER_VERSION	600
#define SOF_TKN_INTEL_DMIC_CLK_MIN		601
#define SOF_TKN_INTEL_DMIC_CLK_MAX		602
#define SOF_TKN_INTEL_DMIC_DUTY_MIN		603
#define SOF_TKN_INTEL_DMIC_DUTY_MAX		604
#define SOF_TKN_INTEL_DMIC_NUM_PDM_ACTIVE	605
#define SOF_TKN_INTEL_DMIC_SAMPLE_RATE		608
#define SOF_TKN_INTEL_DMIC_FIFO_WORD_LENGTH	609
#define SOF_TKN_INTEL_DMIC_UNMUTE_RAMP_TIME_MS	610

#define SOF_TKN_INTEL_DMIC_PDM_CTRL_ID		700
#define SOF_TKN_INTEL_DMIC_PDM_MIC_A_ENABLE	701
#define SOF_TKN_INTEL_DMIC_PDM_MIC_B_ENABLE	702
#define SOF_TKN_INTEL_DMIC_PDM_POLARITY_A	703
#define SOF_TKN_INTEL_DMIC_PDM_POLARITY_B	704
#define SOF_TKN_INTEL_DMIC_PDM_CLK_EDGE		705
#define SOF_TKN_INTEL_DMIC_PDM_SKEW		706

#define SOF_TKN_PROCESS_TYPE			900
#define SOF_PROCESS_EQIIR			2
#define SOF_EFFECT_PAYLOAD_MAX			128
#define SOF_HDA_CAPTURE_PATH_MAX		16

/* Topology & IPC3 Constants */
#define SOF_TPLG_NAME_LEN		44
#define SOF_DMIC_DAI_TYPE_FOURCC	0x43494d44U	/* "DMIC" */
#define SOF_DMIC_WIDGET_PREFIX		"DMIC0"
#define SOF_DMIC_WIDGET_PREFIX_LEN	5
#define SOF_TPLG_PGA_MAX_VOL		65536U
#define SOF_CTRL_TYPE_VALUE_CHAN_SET	1U
#define SOF_CTRL_CMD_VOLUME		0U
#define SOF_TPLG_XRUN_LIMIT_US		1000U
#define SOF_IPC_POLL_STEP_US		10
#define SOF_IPC_IDLE_TIMEOUT_US		100000
#define SOF_IPC_ACK_TIMEOUT_US		500000
#define SOF_MAX_WIDGETS			128

struct snd_soc_tplg_hdr {
	uint32_t	magic;
	uint32_t	abi;
	uint32_t	version;
	uint32_t	type;
	uint32_t	size;
	uint32_t	vendor_type;
	uint32_t	payload_size;
	uint32_t	index;
	uint32_t	count;
} __packed;

struct snd_soc_tplg_private {
	uint32_t	size;
} __packed;

struct snd_soc_tplg_vendor_array {
	uint32_t	size;
	uint32_t	type;
	uint32_t	num_elems;
} __packed;

struct snd_soc_tplg_vendor_value_elem {
	uint32_t	token;
	uint32_t	value;
} __packed;

struct snd_soc_tplg_vendor_uuid_elem {
	uint32_t	token;
	uint8_t		uuid[SOF_UUID_SIZE];
} __packed;

struct snd_soc_tplg_vendor_string_elem {
	uint32_t	token;
	char		string[SOF_TPLG_NAME_LEN];
} __packed;

struct snd_soc_tplg_dapm_widget {
	uint32_t	size;
	uint32_t	id;
	char		name[SOF_TPLG_NAME_LEN];
	char		sname[SOF_TPLG_NAME_LEN];
	int32_t		reg;
	uint32_t	shift;
	uint32_t	mask;
	uint32_t	subseq;
	uint32_t	invert;
	uint32_t	ignore_suspend;
	uint16_t	event_flags;
	uint16_t	event_type;
	uint32_t	num_kcontrols;
	struct snd_soc_tplg_private priv;
} __packed;

struct snd_soc_tplg_dapm_graph_elem {
	char sink[SOF_TPLG_NAME_LEN];
	char control[SOF_TPLG_NAME_LEN];
	char source[SOF_TPLG_NAME_LEN];
} __packed;

struct sof_tplg_mixer_control {
	uint32_t hdr_size;
	uint32_t type;
	char name[SOF_TPLG_NAME_LEN];
	uint32_t access;
	uint32_t ops[3];
	uint32_t tlv_size;
	uint32_t tlv_type;
	int32_t min_db;
	uint32_t step_db;
	uint32_t mute;
	uint32_t tlv_data[29];
	uint32_t size;
	uint32_t min;
	uint32_t max;
	uint32_t platform_max;
} __packed;

struct sof_tplg_bytes_control {
	uint32_t hdr_size;
	uint32_t type;
	uint8_t hdr_rest[196];
	uint32_t size;
	uint32_t max;
	uint32_t mask;
	uint32_t base;
	uint32_t num_regs;
	uint32_t ext_ops[3];
	uint32_t private_size;
} __packed;

struct sof_tplg_abi_header {
	uint32_t magic;
	uint32_t type;
	uint32_t size;
	uint32_t abi;
	uint32_t reserved[4];
} __packed;

/* Helper wrappers combining vendor IPC3 structs with trailing UUID extension */
struct sof_host_new_msg {
	struct sof_ipc_comp_host host;
	struct sof_ipc_comp_ext	ext;
} __packed;

struct sof_volume_new_msg {
	struct sof_ipc_comp_volume vol;
	struct sof_ipc_comp_ext	ext;
} __packed;

struct sof_mixer_new_msg {
	struct sof_ipc_comp_mixer mixer;
	struct sof_ipc_comp_ext ext;
} __packed;

struct sof_dai_new_msg {
	struct sof_ipc_comp_dai	dai;
	struct sof_ipc_comp_ext	ext;
} __packed;

struct sof_buffer_new_msg {
	struct sof_ipc_buffer	buf;
	struct sof_ipc_comp_ext	ext;
} __packed;

struct sof_effect_new_msg {
	struct sof_ipc_comp_process proc;
	uint8_t data[SOF_EFFECT_PAYLOAD_MAX + SOF_UUID_SIZE];
} __packed;

struct sof_dmic_gain_msg {
	struct sof_ipc_reply rhdr;
	uint32_t comp_id;
	uint32_t type;
	uint32_t cmd;
	uint32_t index;
	struct sof_ipc_host_buffer buffer;
	uint32_t num_elems;
	uint32_t elems_remaining;
	uint32_t msg_index;
	uint32_t reserved[6];
	struct {
		uint32_t channel;
		uint32_t value;
	} chanv[SOF_IPC_MAX_CHANNELS];
} __packed;

struct sof_parsed_widget {
	char		name[SOF_TPLG_NAME_LEN];
	char		sname[SOF_TPLG_NAME_LEN];
	uint32_t	tplg_id;
	uint32_t	comp_id;
	uint32_t	pipe_id;
	uint32_t	core;
	uint32_t	periods_sink;
	uint32_t	periods_source;
	uint32_t	frame_fmt;
	uint32_t	buf_size;
	uint32_t	buf_caps;
	uint32_t	dai_type;
	uint32_t	dai_index;
	uint32_t	direction;
	uint32_t	sched_period;
	uint32_t	sched_priority;
	uint32_t	sched_mips;
	uint32_t	sched_frames;
	uint32_t	sched_time_domain;
	uint32_t	sched_dynamic;
	int32_t		pga_min_db;
	uint32_t	pga_step_db;
	uint32_t	pga_min;
	uint32_t	pga_max;
	uint32_t	pga_platform_max;
	bool		has_pga_scale;
	uint8_t		uuid[SOF_UUID_SIZE];
	bool		has_uuid;
	struct sof_ipc_dai_dmic_params dmic;
	bool		has_dmic;
	uint32_t	effect_type;
	uint32_t	effect_payload_size;
	uint8_t		effect_payload[SOF_EFFECT_PAYLOAD_MAX];
};

static bool
sof_parse_effect_control(struct sof_parsed_widget *widget, const uint8_t *data,
    size_t length)
{
	const struct sof_tplg_bytes_control *control;
	const struct sof_tplg_abi_header *abi;

	if (length < sizeof(*control))
		return (false);
	control = (const struct sof_tplg_bytes_control *)data;
	if (control->hdr_size != 204 || control->type != 2 ||
	    control->size != sizeof(*control) ||
	    control->private_size < sizeof(*abi) ||
	    control->private_size > length - sizeof(*control))
		return (false);
	abi = (const struct sof_tplg_abi_header *)(data + sizeof(*control));
	if (abi->magic != 0x00464f53U ||
	    abi->size != control->private_size - sizeof(*abi) ||
	    abi->size > sizeof(widget->effect_payload))
		return (false);
	memcpy(widget->effect_payload, data + sizeof(*control) + sizeof(*abi),
	    abi->size);
	widget->effect_payload_size = abi->size;
	return (true);
}

static int
sof_ipc_tx_locked(struct sof_softc *sc, const void *msg, size_t msg_len,
    void *reply, size_t reply_len)
{
	const uint8_t *src = msg;
	uint8_t *dst = reply;
	struct sof_ipc_reply rep;
	uint32_t val, req_cmd;
	size_t i;
	int elapsed;

	if (!sc->dsp_ready || msg_len < sizeof(struct sof_ipc_cmd_hdr))
		return (EINVAL);

	memcpy(&req_cmd, src + sizeof(uint32_t), sizeof(req_cmd));

	for (elapsed = 0; elapsed < SOF_IPC_IDLE_TIMEOUT_US;
	    elapsed += SOF_IPC_POLL_STEP_US) {
		val = sof_dsp_read4(sc, SOF_DSP_HIPCIDR);
		if (val == UINT32_MAX) {
			device_printf(sc->dev,
			    "DSP BAR4 asleep (0xffffffff) before IPC3 cmd=0x%08x\n",
			    req_cmd);
			return (EIO);
		}
		if ((val & SOF_DSP_IPC_BUSY) == 0)
			break;
		DELAY(SOF_IPC_POLL_STEP_US);
	}
	if ((sof_dsp_read4(sc, SOF_DSP_HIPCIDR) & SOF_DSP_IPC_BUSY) != 0) {
		device_printf(sc->dev, "IPC3 doorbell busy for cmd=0x%08x\n",
		    req_cmd);
		return (EBUSY);
	}

	if ((sof_dsp_read4(sc, SOF_DSP_HIPCTDR) & SOF_DSP_IPC_BUSY) != 0) {
		sof_dsp_write4(sc, SOF_DSP_HIPCTDR, SOF_DSP_IPC_BUSY);
		sof_dsp_write4(sc, SOF_DSP_HIPCTDA, SOF_DSP_IPC_DONE);
	}

	for (i = 0; i + sizeof(uint32_t) <= msg_len; i += sizeof(uint32_t)) {
		memcpy(&val, src + i, sizeof(uint32_t));
		sof_dsp_write4(sc, sc->ipc_inbox_off + i, val);
	}
	for (; i < msg_len; i++)
		bus_write_1(sc->dsp_res, sc->ipc_inbox_off + i, src[i]);

	sof_dsp_write4(sc, SOF_DSP_HIPCIDA, SOF_DSP_IPC_DONE);
	sof_dsp_write4(sc, SOF_DSP_HIPCIDR, SOF_DSP_IPC_BUSY);
	/* Wait for the DSP to accept the request. */
	for (elapsed = 0; elapsed < SOF_IPC_ACK_TIMEOUT_US;
	    elapsed += SOF_IPC_POLL_STEP_US) {
		val = sof_dsp_read4(sc, SOF_DSP_HIPCIDA);
		if (val == UINT32_MAX) {
			device_printf(sc->dev,
			    "DSP BAR4 asleep (0xffffffff) waiting HIPCIDA for cmd=0x%08x\n",
			    req_cmd);
			return (EIO);
		}
		if ((val & SOF_DSP_IPC_DONE) != 0)
			break;
		DELAY(SOF_IPC_POLL_STEP_US);
	}
	if ((sof_dsp_read4(sc, SOF_DSP_HIPCIDA) & SOF_DSP_IPC_DONE) == 0) {
		device_printf(sc->dev,
		    "IPC3 timeout waiting HIPCIDA for cmd=0x%08x\n", req_cmd);
		return (ETIMEDOUT);
	}
	{
		bus_size_t rep_box = sc->ipc_inbox_off;

		rep.hdr.size = sof_dsp_read4(sc, rep_box);
		rep.hdr.cmd = sof_dsp_read4(sc, rep_box + sizeof(uint32_t));
		rep.error = (int32_t)sof_dsp_read4(sc,
		    rep_box + sizeof(struct sof_ipc_cmd_hdr));

		if (rep.hdr.size == UINT32_MAX) {
			device_printf(sc->dev,
			    "DSP BAR4 asleep (0xffffffff) reading reply for cmd=0x%08x\\n",
			    req_cmd);
			return (EIO);
		}

		if (rep.hdr.size < sizeof(rep) ||
		    (rep.hdr.cmd != req_cmd && rep.hdr.cmd != SOF_IPC_GLB_REPLY)) {
			device_printf(sc->dev,
			    "IPC3 invalid reply for cmd=0x%08x: reply_cmd=0x%08x size=%u\\n",
			    req_cmd, rep.hdr.cmd, rep.hdr.size);
			sof_dsp_write4(sc, SOF_DSP_HIPCIDA, SOF_DSP_IPC_DONE);
			if ((sof_dsp_read4(sc, SOF_DSP_HIPCTDR) & SOF_DSP_IPC_BUSY) != 0) {
				sof_dsp_write4(sc, SOF_DSP_HIPCTDR, SOF_DSP_IPC_BUSY);
				sof_dsp_write4(sc, SOF_DSP_HIPCTDA, SOF_DSP_IPC_DONE);
			}
			return (EPROTO);
		}

		if (reply != NULL && reply_len > 0) {
			size_t copy_len = MIN(reply_len, rep.hdr.size);
			for (i = 0; i + sizeof(uint32_t) <= copy_len;
			    i += sizeof(uint32_t)) {
				val = sof_dsp_read4(sc, rep_box + i);
				memcpy(dst + i, &val, sizeof(uint32_t));
			}
			for (; i < copy_len; i++)
				dst[i] = bus_read_1(sc->dsp_res, rep_box + i);
		}
	}

	sof_dsp_write4(sc, SOF_DSP_HIPCIDA, SOF_DSP_IPC_DONE);
	if ((sof_dsp_read4(sc, SOF_DSP_HIPCTDR) & SOF_DSP_IPC_BUSY) != 0) {
		sof_dsp_write4(sc, SOF_DSP_HIPCTDR, SOF_DSP_IPC_BUSY);
		sof_dsp_write4(sc, SOF_DSP_HIPCTDA, SOF_DSP_IPC_DONE);
	}

	if (rep.error < 0) {
		device_printf(sc->dev,
		    "IPC3 cmd=0x%08x rejected by DSP: reply_cmd=0x%08x err=%d\n",
		    req_cmd, rep.hdr.cmd, rep.error);
		return (EIO);
	}

	return (0);
}

int
sof_ipc_tx(struct sof_softc *sc, const void *msg, size_t msg_len,
    void *reply, size_t reply_len)
{
	int err;

	mtx_lock(&sc->ipc_mtx);
	err = sof_ipc_tx_locked(sc, msg, msg_len, reply, reply_len);
	mtx_unlock(&sc->ipc_mtx);
	return (err);
}

static uint32_t
sof_dmic_db_to_gain(int32_t db)
{
	static const uint32_t gains[] = {
		207U, 233U, 261U, 293U, 328U, 369U, 414U, 464U,
		521U, 584U, 655U, 735U, 825U, 926U, 1039U, 1165U,
		1308U, 1467U, 1646U, 1847U, 2072U, 2325U, 2609U, 2927U,
		3285U, 3685U, 4135U, 4640U, 5206U, 5841U, 6554U, 7353U,
		8250U, 9257U, 10387U, 11654U, 13076U, 14672U, 16462U, 18471U,
		20724U, 23253U, 26090U, 29274U, 32846U, 36854U, 41350U, 46396U,
		52057U, 58409U, 65536U, 73533U, 82505U, 92572U, 103868U, 116541U,
		130762U, 146717U, 164619U, 184706U, 207243U, 232531U, 260904U, 292739U,
		328458U, 368536U, 413504U, 463959U, 520571U, 584090U, 655360U, 735326U,
		825049U, 925721U, 1038676U, 1165413U, 1307615U, 1467168U, 1646190U, 1847055U,
		2072430U, 2325305U, 2609035U, 2927386U, 3284581U, 3685360U, 4135042U, 4639593U,
		5205710U, 5840902U, 6553600U,
	};
	uint32_t index, fraction;

	db = MAX(-5000, MIN(db, 4000));
	index = (uint32_t)(db + 5000) / 100;
	fraction = (uint32_t)(db + 5000) % 100;
	if (fraction == 0)
		return (gains[index]);
	return (gains[index] +
	    ((gains[index + 1] - gains[index]) * fraction + 50) / 100);
}

static uint32_t
sof_dmic_percent_to_gain(struct sof_softc *sc, unsigned value)
{
	int32_t min_db, max_db, db;

	value = MIN(value, 100U);
	if (value == 0)
		return (0);
	if (sc->dmic_gain_step_db == 0)
		return ((value * SOF_TPLG_PGA_MAX_VOL + 50) / 100);
	min_db = sc->dmic_gain_min_db;
	max_db = min_db + (int32_t)(sc->dmic_gain_step_db *
	    sc->dmic_gain_steps);
	db = (int32_t)((2000U * value + 50U) / 100U);
	return (sof_dmic_db_to_gain(MAX(min_db, MIN(db, max_db))));
}

int
sof_ipc_set_dmic_gain(struct sof_softc *sc, unsigned left, unsigned right)
{
	struct sof_dmic_gain_msg msg;
	struct sof_ipc_reply reply;
	size_t msg_len;
	unsigned channel, value;
	int error;

	if (!sc->dsp_ready || sc->dmic_pga_comp_id == 0)
		return (ENODEV);
	if (sc->dmic_channels == 0 || sc->dmic_channels > SOF_IPC_MAX_CHANNELS)
		return (EINVAL);
	memset(&msg, 0, sizeof(msg));
	msg_len = offsetof(struct sof_dmic_gain_msg, chanv) +
	    sc->dmic_channels * sizeof(msg.chanv[0]);
	msg.rhdr.hdr.size = msg_len;
	msg.rhdr.hdr.cmd = SOF_IPC_GLB_COMP_MSG | SOF_IPC_COMP_SET_VALUE;
	msg.comp_id = sc->dmic_pga_comp_id;
	msg.type = SOF_CTRL_TYPE_VALUE_CHAN_SET;
	msg.cmd = SOF_CTRL_CMD_VOLUME;
	msg.num_elems = sc->dmic_channels;
	for (channel = 0; channel < sc->dmic_channels; channel++) {
		value = MIN((channel & 1) == 0 ? left : right, 100U);
		msg.chanv[channel].channel = channel;
		msg.chanv[channel].value = sof_dmic_percent_to_gain(sc, value);
		SOF_DBG(sc, "DMIC gain channel=%u percent=%u q16=0x%08x\n",
		    channel, value, msg.chanv[channel].value);
	}
	error = sof_ipc_tx(sc, &msg, msg_len, &reply, sizeof(reply));
	if (error != 0 || !sc->hda_cap_ready || sc->hda_in_pga_comp_id == 0)
		return (error);
	msg_len = offsetof(struct sof_dmic_gain_msg, chanv) +
	    2 * sizeof(msg.chanv[0]);
	msg.rhdr.hdr.size = msg_len;
	msg.comp_id = sc->hda_in_pga_comp_id;
	msg.num_elems = 2;
	for (channel = 0; channel < 2; channel++) {
		value = MIN(channel == 0 ? left : right, 100U);
		msg.chanv[channel].channel = channel;
		msg.chanv[channel].value = value == 0 ? 0 :
		    MIN(sof_dmic_db_to_gain(1200), sc->dmic_gain_max);
	}
	error = sof_ipc_tx(sc, &msg, msg_len, &reply, sizeof(reply));
	if (error == 0)
		SOF_DBG(sc, "HDA capture PGA comp=%u gain q16=0x%08x:0x%08x\n",
		    msg.comp_id, msg.chanv[0].value, msg.chanv[1].value);
	return (error);
}

static void
sof_apply_vendor_token(struct sof_parsed_widget *w, uint32_t token,
    uint32_t value, int *cur_pdm)
{
	switch (token) {
	case SOF_TKN_BUF_SIZE:
		w->buf_size = value;
		break;
	case SOF_TKN_BUF_CAPS:
		w->buf_caps = value;
		break;
	case SOF_TKN_COMP_PERIOD_SINK_COUNT:
		w->periods_sink = value;
		break;
	case SOF_TKN_COMP_PERIOD_SOURCE_COUNT:
		w->periods_source = value;
		break;
	case SOF_TKN_COMP_FORMAT:
		w->frame_fmt = value;
		break;
	case SOF_TKN_COMP_CORE_ID:
		w->core = value;
		break;
	case SOF_TKN_SCHED_PERIOD:
		w->sched_period = value;
		break;
	case SOF_TKN_SCHED_PRIORITY:
		w->sched_priority = value;
		break;
	case SOF_TKN_SCHED_MIPS:
		w->sched_mips = value;
		break;
	case SOF_TKN_SCHED_CORE:
		w->core = value;
		break;
	case SOF_TKN_SCHED_FRAMES:
		w->sched_frames = value;
		break;
	case SOF_TKN_SCHED_TIME_DOMAIN:
		w->sched_time_domain = value;
		break;
	case SOF_TKN_SCHED_DYNAMIC_PIPELINE:
		w->sched_dynamic = value;
		break;
	case SOF_TKN_DAI_TYPE:
		if (value == SOF_DMIC_DAI_TYPE_FOURCC)
			w->dai_type = SOF_DAI_INTEL_DMIC;
		else
			w->dai_type = value;
		break;
	case SOF_TKN_DAI_INDEX:
		w->dai_index = value;
		break;
	case SOF_TKN_DAI_DIRECTION:
		w->direction = value;
		break;
	case SOF_TKN_INTEL_DMIC_DRIVER_VERSION:
		w->dmic.driver_ipc_version = value;
		w->has_dmic = true;
		break;
	case SOF_TKN_INTEL_DMIC_CLK_MIN:
		w->dmic.pdmclk_min = value;
		break;
	case SOF_TKN_INTEL_DMIC_CLK_MAX:
		w->dmic.pdmclk_max = value;
		break;
	case SOF_TKN_INTEL_DMIC_DUTY_MIN:
		w->dmic.duty_min = (uint16_t)value;
		break;
	case SOF_TKN_INTEL_DMIC_DUTY_MAX:
		w->dmic.duty_max = (uint16_t)value;
		break;
	case SOF_TKN_INTEL_DMIC_NUM_PDM_ACTIVE:
		w->dmic.num_pdm_active = value;
		break;
	case SOF_TKN_INTEL_DMIC_SAMPLE_RATE:
		w->dmic.fifo_fs = value;
		break;
	case SOF_TKN_INTEL_DMIC_FIFO_WORD_LENGTH:
		w->dmic.fifo_bits = (uint16_t)value;
		w->dmic.fifo_bits_b = (uint16_t)value;
		break;
	case SOF_TKN_INTEL_DMIC_UNMUTE_RAMP_TIME_MS:
		w->dmic.unmute_ramp_time = value;
		break;
	case SOF_TKN_INTEL_DMIC_PDM_CTRL_ID:
		if (value < SOF_DAI_INTEL_DMIC_NUM_CTRL) {
			*cur_pdm = (int)value;
			w->dmic.pdm[*cur_pdm].id = (uint16_t)value;
		}
		break;
	case SOF_TKN_INTEL_DMIC_PDM_MIC_A_ENABLE:
		if (*cur_pdm >= 0)
			w->dmic.pdm[*cur_pdm].enable_mic_a = (uint16_t)value;
		break;
	case SOF_TKN_INTEL_DMIC_PDM_MIC_B_ENABLE:
		if (*cur_pdm >= 0)
			w->dmic.pdm[*cur_pdm].enable_mic_b = (uint16_t)value;
		break;
	case SOF_TKN_INTEL_DMIC_PDM_POLARITY_A:
		if (*cur_pdm >= 0)
			w->dmic.pdm[*cur_pdm].polarity_mic_a = (uint16_t)value;
		break;
	case SOF_TKN_INTEL_DMIC_PDM_POLARITY_B:
		if (*cur_pdm >= 0)
			w->dmic.pdm[*cur_pdm].polarity_mic_b = (uint16_t)value;
		break;
	case SOF_TKN_INTEL_DMIC_PDM_CLK_EDGE:
		if (*cur_pdm >= 0)
			w->dmic.pdm[*cur_pdm].clk_edge = (uint16_t)value;
		break;
	case SOF_TKN_INTEL_DMIC_PDM_SKEW:
		if (*cur_pdm >= 0)
			w->dmic.pdm[*cur_pdm].skew = (uint16_t)value;
		break;
	default:
		break;
	}
}

static void
sof_parse_widget_tokens(struct sof_parsed_widget *w, const uint8_t *priv,
    size_t priv_len)
{
	size_t off = 0;
	int cur_pdm = -1;

	while (off + sizeof(struct snd_soc_tplg_vendor_array) <= priv_len) {
		const struct snd_soc_tplg_vendor_array *arr =
		    (const struct snd_soc_tplg_vendor_array *)(priv + off);
		size_t elem_off = off + sizeof(*arr);
		uint32_t i;

		if (arr->size < sizeof(*arr) || off + arr->size > priv_len)
			break;

		if (arr->type == SND_SOC_TPLG_TUPLE_TYPE_UUID) {
			for (i = 0; i < arr->num_elems &&
			    elem_off + sizeof(struct snd_soc_tplg_vendor_uuid_elem) <= off + arr->size;
			    i++, elem_off += sizeof(struct snd_soc_tplg_vendor_uuid_elem)) {
				const struct snd_soc_tplg_vendor_uuid_elem *ue =
				    (const struct snd_soc_tplg_vendor_uuid_elem *)(priv + elem_off);
				if (ue->token == SOF_TKN_COMP_UUID) {
					memcpy(w->uuid, ue->uuid, SOF_UUID_SIZE);
					w->has_uuid = true;
				}
			}
		} else if (arr->type == SND_SOC_TPLG_TUPLE_TYPE_STRING) {
			for (i = 0; i < arr->num_elems &&
			    elem_off + sizeof(struct snd_soc_tplg_vendor_string_elem) <= off + arr->size;
			    i++, elem_off += sizeof(struct snd_soc_tplg_vendor_string_elem)) {
				const struct snd_soc_tplg_vendor_string_elem *se =
				    (const struct snd_soc_tplg_vendor_string_elem *)(priv + elem_off);
				if (se->token == SOF_TKN_DAI_TYPE &&
				    strncmp(se->string, "HDA", sizeof(se->string)) == 0)
					w->dai_type = SOF_DAI_INTEL_HDA;
				else if (se->token == SOF_TKN_PROCESS_TYPE &&
				    strncmp(se->string, "EQIIR", sizeof(se->string)) == 0)
					w->effect_type = SOF_PROCESS_EQIIR;
			}
		} else if (arr->type == SND_SOC_TPLG_TUPLE_TYPE_WORD ||
		    arr->type == SND_SOC_TPLG_TUPLE_TYPE_SHORT ||
		    arr->type == SND_SOC_TPLG_TUPLE_TYPE_BOOL) {
			for (i = 0; i < arr->num_elems &&
			    elem_off + sizeof(struct snd_soc_tplg_vendor_value_elem) <= off + arr->size;
			    i++, elem_off += sizeof(struct snd_soc_tplg_vendor_value_elem)) {
				const struct snd_soc_tplg_vendor_value_elem *ve =
				    (const struct snd_soc_tplg_vendor_value_elem *)(priv + elem_off);
				sof_apply_vendor_token(w, ve->token, ve->value,
				    &cur_pdm);
			}
		}
		off += arr->size;
	}
}

/* Extract DMIC DAI hardware tokens from SND_SOC_TPLG_TYPE_DAI payload */
static void
sof_parse_dai_section(struct sof_parsed_widget *dmic_dai,
    const uint8_t *payload, size_t payload_len)
{
	struct sof_parsed_widget cand;
	size_t off;
	int cur_pdm = -1;

	memset(&cand, 0, sizeof(cand));
	for (off = 0; off + sizeof(struct snd_soc_tplg_vendor_value_elem) <= payload_len;
	    off += sizeof(uint32_t)) {
		uint32_t tok, val;
		memcpy(&tok, payload + off, sizeof(tok));
		memcpy(&val, payload + off + sizeof(uint32_t), sizeof(val));

		if (tok == SOF_TKN_INTEL_DMIC_DRIVER_VERSION && val > 0) {
			memset(&cand, 0, sizeof(cand));
			cur_pdm = -1;
		}
		sof_apply_vendor_token(&cand, tok, val, &cur_pdm);

		if (tok == SOF_TKN_DAI_INDEX &&
		    cand.dai_type == SOF_DAI_INTEL_DMIC &&
		    cand.dai_index == dmic_dai->dai_index &&
		    cand.has_dmic) {
			size_t tail;
			for (tail = off + sizeof(uint32_t);
			    tail + sizeof(struct snd_soc_tplg_vendor_value_elem) <= payload_len;
			    tail += sizeof(uint32_t)) {
				uint32_t t2, v2;
				memcpy(&t2, payload + tail, sizeof(t2));
				memcpy(&v2, payload + tail + sizeof(uint32_t), sizeof(v2));
				if (t2 == SOF_TKN_INTEL_DMIC_DRIVER_VERSION)
					break;
				sof_apply_vendor_token(&cand, t2, v2, &cur_pdm);
			}
			dmic_dai->dmic = cand.dmic;
			dmic_dai->has_dmic = true;
			return;
		}
	}
}

static size_t
sof_init_comp_hdr(struct sof_ipc_comp *comp, struct sof_ipc_comp_ext *ext,
    size_t base_size, uint32_t cmd, uint32_t id, enum sof_comp_type type,
    const struct sof_parsed_widget *w)
{
	comp->hdr.cmd = cmd;
	comp->id = id;
	comp->type = type;
	comp->pipeline_id = w->pipe_id;
	comp->core = w->core;
	if (w->has_uuid) {
		comp->ext_data_length = SOF_UUID_SIZE;
		comp->hdr.size = (uint32_t)(base_size + SOF_UUID_SIZE);
		memcpy(ext->uuid, w->uuid, SOF_UUID_SIZE);
	} else {
		comp->ext_data_length = 0;
		comp->hdr.size = (uint32_t)base_size;
	}
	return (comp->hdr.size);
}

static size_t
sof_init_effect_msg(struct sof_effect_new_msg *msg,
    const struct sof_parsed_widget *widget, uint32_t frame_fmt)
{
	struct sof_ipc_comp comp;
	struct sof_ipc_comp_ext ext;
	size_t payload_size, msg_size;

	payload_size = widget->effect_payload_size;
	if (widget->effect_type != SOF_PROCESS_EQIIR ||
	    payload_size > SOF_EFFECT_PAYLOAD_MAX)
		return (0);
	memset(msg, 0, sizeof(*msg));
	memset(&comp, 0, sizeof(comp));
	memcpy(msg->data, widget->effect_payload, payload_size);
	msg_size = sof_init_comp_hdr(&comp, &ext,
	    sizeof(msg->proc) + payload_size,
	    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
	    widget->comp_id, SOF_COMP_EQ_IIR, widget);
	memcpy(msg, &comp, sizeof(comp));
	if (widget->has_uuid)
		memcpy(msg->data + payload_size, &ext, sizeof(ext));
	msg->proc.config.hdr.size = sizeof(msg->proc.config);
	msg->proc.config.periods_sink = widget->periods_sink;
	msg->proc.config.periods_source = widget->periods_source;
	msg->proc.config.frame_fmt = frame_fmt;
	msg->proc.config.xrun_action = SOF_XRUN_STOP;
	msg->proc.size = payload_size;
	msg->proc.type = widget->effect_type;
	return (msg_size);
}

struct sof_hda_capture_path {
	struct sof_parsed_widget *widgets[SOF_HDA_CAPTURE_PATH_MAX];
	struct sof_parsed_widget *scheduler;
	size_t count;
};

static int
sof_find_hda_capture_path(const uint8_t *base, size_t total,
    struct sof_parsed_widget *widgets, size_t nwidgets,
    struct sof_hda_capture_path *path)
{
	struct sof_parsed_widget *current, *next;
	const struct snd_soc_tplg_hdr *hdr;
	const struct snd_soc_tplg_dapm_graph_elem *edge;
	size_t index, off, start, end, pos, matches;
	unsigned int pga_count;

	memset(path, 0, sizeof(*path));
	current = NULL;
	for (index = 0; index < nwidgets; index++) {
		if (strcmp(widgets[index].name, "HDA1.IN") != 0)
			continue;
		if (current != NULL)
			return (EINVAL);
		current = &widgets[index];
	}
	if (current == NULL)
		return (ENOENT);
	if (current->tplg_id != SND_SOC_TPLG_DAPM_DAI_IN ||
	    current->dai_type != SOF_DAI_INTEL_HDA ||
	    current->dai_index != 1 || current->direction != SOF_IPC_STREAM_CAPTURE)
		return (EINVAL);
	for (index = 0; index < nwidgets; index++) {
		if (widgets[index].pipe_id != current->pipe_id ||
		    widgets[index].tplg_id != SND_SOC_TPLG_DAPM_SCHEDULER ||
		    strcmp(widgets[index].sname, current->name) != 0)
			continue;
		if (path->scheduler != NULL)
			return (EINVAL);
		path->scheduler = &widgets[index];
	}
	if (path->scheduler == NULL)
		return (ENOENT);
	path->widgets[path->count++] = current;
	pga_count = 0;
	for (;;) {
		next = NULL;
		matches = 0;
		for (off = 0; off < total; off = end) {
			if (total - off < sizeof(*hdr))
				return (EINVAL);
			hdr = (const struct snd_soc_tplg_hdr *)(base + off);
			if (hdr->magic != SND_SOC_TPLG_MAGIC ||
			    hdr->size < sizeof(*hdr) || hdr->size > total - off)
				return (EINVAL);
			start = off + hdr->size;
			if (hdr->payload_size > total - start)
				return (EINVAL);
			end = start + hdr->payload_size;
			if (hdr->type != SND_SOC_TPLG_TYPE_DAPM_GRAPH ||
			    hdr->index != current->pipe_id)
				continue;
			if (hdr->count > hdr->payload_size / sizeof(*edge))
				return (EINVAL);
			for (pos = 0; pos < hdr->count; pos++) {
				edge = (const struct snd_soc_tplg_dapm_graph_elem *)
				    (base + start + pos * sizeof(*edge));
				if (strncmp(edge->source, current->name, SOF_TPLG_NAME_LEN) != 0)
					continue;
				matches++;
				for (index = 0; index < nwidgets; index++) {
					if (widgets[index].pipe_id == current->pipe_id &&
					    strncmp(edge->sink, widgets[index].name,
					    SOF_TPLG_NAME_LEN) == 0) {
						if (next != NULL)
							return (EINVAL);
						next = &widgets[index];
					}
				}
			}
		}
		if (matches != 1 || next == NULL)
			return (EINVAL);
		if ((current->tplg_id == SND_SOC_TPLG_DAPM_BUFFER) ==
		    (next->tplg_id == SND_SOC_TPLG_DAPM_BUFFER))
			return (EINVAL);
		for (index = 0; index < path->count; index++)
			if (path->widgets[index] == next)
				return (EINVAL);
		if (path->count == SOF_HDA_CAPTURE_PATH_MAX)
			return (E2BIG);
		if (next->tplg_id == SND_SOC_TPLG_DAPM_PGA)
			pga_count++;
		else if (next->tplg_id == SND_SOC_TPLG_DAPM_EFFECT &&
		    (next->effect_type != SOF_PROCESS_EQIIR ||
		    next->effect_payload_size == 0))
			return (EINVAL);
		else if (next->tplg_id != SND_SOC_TPLG_DAPM_BUFFER &&
		    next->tplg_id != SND_SOC_TPLG_DAPM_EFFECT &&
		    next->tplg_id != SND_SOC_TPLG_DAPM_AIF_OUT)
			return (EINVAL);
		path->widgets[path->count++] = next;
		if (next->tplg_id == SND_SOC_TPLG_DAPM_AIF_OUT)
			return (pga_count == 1 && strcmp(next->name, "PCM0C") == 0 ? 0 : EINVAL);
		current = next;
	}
}

static int
sof_playback_tplg_init(struct sof_softc *sc, struct sof_parsed_widget *widgets,
    size_t nwidgets)
{
	static const char *names[] = {
		"PCM0P", "BUF30.0", "PGA30.0", "BUF30.1", "MIXER1.0",
		"BUF1.0", "PGA1.0", "BUF1.1", "HDA0.OUT",
		"PIPELINE.30.HDA0.OUT", "PIPELINE.1.HDA0.OUT"
	};
	static const uint32_t ids[] = {
		SND_SOC_TPLG_DAPM_AIF_IN, SND_SOC_TPLG_DAPM_BUFFER,
		SND_SOC_TPLG_DAPM_PGA, SND_SOC_TPLG_DAPM_BUFFER,
		SND_SOC_TPLG_DAPM_MIXER, SND_SOC_TPLG_DAPM_BUFFER,
		SND_SOC_TPLG_DAPM_PGA, SND_SOC_TPLG_DAPM_BUFFER,
		SND_SOC_TPLG_DAPM_DAI_LINK_OUT, SND_SOC_TPLG_DAPM_SCHEDULER,
		SND_SOC_TPLG_DAPM_SCHEDULER
	};
	struct sof_parsed_widget *path[nitems(names)];
	struct sof_ipc_reply rep;
	struct sof_ipc_comp_reply crep;
	struct sof_ipc_pipe_new pipe;
	struct sof_ipc_pipe_ready ready;
	struct sof_ipc_pipe_comp_connect conn;
	struct sof_ipc_dai_config cfg;
	const uint8_t *base = sc->tplg_blob.data;
	size_t total = sc->tplg_blob.size, off, i, j, msg_len;
	bool found[nitems(names) - 3];
	int err;

	memset(path, 0, sizeof(path));
	memset(found, 0, sizeof(found));
	for (i = 0; i < nwidgets; i++) {
		for (j = 0; j < nitems(names); j++) {
			if (strcmp(widgets[i].name, names[j]) == 0) {
				if (path[j] != NULL || widgets[i].tplg_id != ids[j])
					return (EINVAL);
				path[j] = &widgets[i];
			}
		}
	}
	for (i = 0; i < nitems(names); i++) {
		if (path[i] == NULL) {
			device_printf(sc->dev, "playback topology missing widget '%s'\n", names[i]);
			return (ENOENT);
		}
	}
	if (path[8]->dai_type != SOF_DAI_INTEL_HDA ||
	    path[0]->pipe_id != path[9]->pipe_id ||
	    path[8]->pipe_id != path[10]->pipe_id ||
	    strcmp(path[9]->sname, path[8]->name) != 0 ||
	    strcmp(path[10]->sname, path[8]->name) != 0)
		return (EINVAL);
	for (off = 0; off + sizeof(struct snd_soc_tplg_hdr) <= total;) {
		const struct snd_soc_tplg_hdr *hdr =
		    (const struct snd_soc_tplg_hdr *)(base + off);
		size_t start = off + hdr->size;
		size_t end = start + hdr->payload_size;

		if (hdr->magic != SND_SOC_TPLG_MAGIC || hdr->size < sizeof(*hdr) ||
		    start < off || end < start || end > total)
			return (EINVAL);
		if (hdr->type == SND_SOC_TPLG_TYPE_DAPM_GRAPH) {
			size_t pos;
			for (pos = start; pos + sizeof(struct snd_soc_tplg_dapm_graph_elem) <= end;
			    pos += sizeof(struct snd_soc_tplg_dapm_graph_elem)) {
				const struct snd_soc_tplg_dapm_graph_elem *edge =
				    (const struct snd_soc_tplg_dapm_graph_elem *)(base + pos);
				for (i = 0; i < nitems(found); i++) {
					if (strncmp(edge->source, names[i], SOF_TPLG_NAME_LEN) == 0 &&
					    strncmp(edge->sink, names[i + 1], SOF_TPLG_NAME_LEN) == 0)
						found[i] = true;
				}
			}
		}
		off = end;
	}
	for (i = 0; i < nitems(found); i++) {
		if (!found[i]) {
			device_printf(sc->dev, "playback topology missing route '%s' -> '%s'\n",
			    names[i], names[i + 1]);
			return (EINVAL);
		}
	}
	for (i = 0; i < nitems(path); i++)
		path[i]->comp_id = 100 + i;
	for (i = 9; i < nitems(path); i++) {
		memset(&pipe, 0, sizeof(pipe));
		pipe.hdr.size = sizeof(pipe);
		pipe.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_PIPE_NEW;
		pipe.comp_id = path[i]->comp_id;
		pipe.pipeline_id = path[i]->pipe_id;
		pipe.sched_id = path[8]->comp_id;
		pipe.core = path[i]->core;
		pipe.period = path[i]->sched_period;
		pipe.priority = path[i]->sched_priority;
		pipe.period_mips = path[i]->sched_mips;
		pipe.frames_per_sched = path[i]->sched_frames;
		pipe.xrun_limit_usecs = SOF_TPLG_XRUN_LIMIT_US;
		pipe.time_domain = path[i]->sched_time_domain;
		memset(&crep, 0, sizeof(crep));
		err = sof_ipc_tx(sc, &pipe, sizeof(pipe), &crep, sizeof(crep));
		if (err != 0)
			return (err);
		SOF_DBG(sc, "playback PIPE_NEW '%s': pipeline=%u comp=%u sched=%u period=%u priority=%u mips=%u frames=%u core=%u time_domain=%u reply_cmd=0x%08x reply_err=%d\n",
		    path[i]->name, pipe.pipeline_id, pipe.comp_id, pipe.sched_id,
		    pipe.period, pipe.priority, pipe.period_mips,
		    pipe.frames_per_sched, pipe.core, pipe.time_domain,
		    crep.rhdr.hdr.cmd, crep.rhdr.error);
	}
	for (i = 0; i < 9; i++) {
		struct sof_parsed_widget *w = path[i];
		if (w->tplg_id == SND_SOC_TPLG_DAPM_BUFFER) {
			struct sof_buffer_new_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.buf.comp, &msg.ext, sizeof(msg.buf),
			    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_BUFFER_NEW,
			    w->comp_id, SOF_COMP_BUFFER, w);
			msg.buf.size = w->buf_size;
			msg.buf.caps = w->buf_caps;
			if (strcmp(w->name, "BUF1.1") == 0)
				SOF_DBG(sc, "playback BUF1.1 comp=%u pipe=%u size=%u caps=0x%x\n",
				    w->comp_id, w->pipe_id, w->buf_size, w->buf_caps);
			err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		} else if (w->tplg_id == SND_SOC_TPLG_DAPM_AIF_IN) {
			struct sof_host_new_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.host.comp, &msg.ext, sizeof(msg.host),
			    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
			    w->comp_id, SOF_COMP_HOST, w);
			msg.host.config.hdr.size = sizeof(msg.host.config);
			msg.host.config.periods_sink = w->periods_sink;
			msg.host.config.periods_source = w->periods_source;
			msg.host.config.frame_fmt = SOF_IPC_FRAME_S32_LE;
			msg.host.config.xrun_action = SOF_XRUN_STOP;
			msg.host.direction = SOF_IPC_STREAM_PLAYBACK;
			err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		} else if (w->tplg_id == SND_SOC_TPLG_DAPM_PGA) {
			struct sof_volume_new_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.vol.comp, &msg.ext, sizeof(msg.vol),
			    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
			    w->comp_id, SOF_COMP_VOLUME, w);
			msg.vol.config.hdr.size = sizeof(msg.vol.config);
			msg.vol.config.periods_sink = w->periods_sink;
			msg.vol.config.periods_source = w->periods_source;
			msg.vol.config.frame_fmt = SOF_IPC_FRAME_S32_LE;
			msg.vol.config.xrun_action = SOF_XRUN_STOP;
			msg.vol.channels = 2;
			msg.vol.max_value = SOF_TPLG_PGA_MAX_VOL;
			err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		} else if (w->tplg_id == SND_SOC_TPLG_DAPM_MIXER) {
			struct sof_mixer_new_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.mixer.comp, &msg.ext, sizeof(msg.mixer),
			    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
			    w->comp_id, SOF_COMP_MIXER, w);
			msg.mixer.config.hdr.size = sizeof(msg.mixer.config);
			msg.mixer.config.periods_sink = w->periods_sink;
			msg.mixer.config.periods_source = w->periods_source;
			msg.mixer.config.frame_fmt = SOF_IPC_FRAME_S32_LE;
			msg.mixer.config.xrun_action = SOF_XRUN_STOP;
SOF_DBG(sc, "MIXER1.0 COMP_NEW comp=%u sink_periods=%u source_periods=%u frame_fmt=%u xrun_action=%u\n",
			    w->comp_id, msg.mixer.config.periods_sink,
			    msg.mixer.config.periods_source,
			    msg.mixer.config.frame_fmt, msg.mixer.config.xrun_action);
			err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		} else if (w->tplg_id == SND_SOC_TPLG_DAPM_DAI_OUT ||
		    w->tplg_id == SND_SOC_TPLG_DAPM_DAI_LINK_OUT) {
			struct sof_dai_new_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.dai.comp, &msg.ext, sizeof(msg.dai),
			    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
			    w->comp_id, SOF_COMP_DAI, w);
			msg.dai.config.hdr.size = sizeof(msg.dai.config);
			msg.dai.config.periods_sink = w->periods_sink;
			msg.dai.config.periods_source = w->periods_source;
			msg.dai.config.frame_fmt = SOF_IPC_FRAME_S32_LE;
			msg.dai.config.xrun_action = SOF_XRUN_STOP;
			msg.dai.direction = SOF_IPC_STREAM_PLAYBACK;
			msg.dai.dai_index = w->dai_index;
			msg.dai.type = w->dai_type;
			SOF_DBG(sc, "playback DAI COMP_NEW '%s': cmd=0x%08x size=%u ext=%u comp=%u type=%u pipe=%u core=%u dai_index=%u direction=%u dai_type=%u\n",
			    w->name, msg.dai.comp.hdr.cmd, msg.dai.comp.hdr.size,
			    msg.dai.comp.ext_data_length, msg.dai.comp.id,
			    msg.dai.comp.type, msg.dai.comp.pipeline_id, msg.dai.comp.core,
			    msg.dai.dai_index, msg.dai.direction, msg.dai.type);
			memset(&crep, 0, sizeof(crep));
			err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
			if (err == 0)
				SOF_DBG(sc, "playback DAI COMP_NEW '%s' reply_cmd=0x%08x reply_err=%d\n",
				    w->name, crep.rhdr.hdr.cmd, crep.rhdr.error);
		} else {
			device_printf(sc->dev, "playback widget '%s' not created: unsupported tplg_id=%u comp=%u pipe=%u core=%u dai_index=%u\n",
			    w->name, w->tplg_id, w->comp_id, w->pipe_id,
			    w->core, w->dai_index);
			continue;
		}
		if (err != 0) {
			device_printf(sc->dev, "playback widget '%s' creation failed: %d\n", w->name, err);
			return (err);
		}
		SOF_DBG(sc, "playback widget '%s' created: pipe=%u comp=%u\n",
		    w->name, w->pipe_id, w->comp_id);
	}
	memset(&conn, 0, sizeof(conn));
	conn.hdr.size = sizeof(conn);
	conn.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_CONNECT;
	for (i = 0; i < nitems(found); i++) {
		conn.source_id = path[i]->comp_id;
		conn.sink_id = path[i + 1]->comp_id;
		SOF_DBG(sc, "playback COMP_CONNECT %u -> %u ('%s' -> '%s')\n",
		    conn.source_id, conn.sink_id, path[i]->name, path[i + 1]->name);
		err = sof_ipc_tx(sc, &conn, sizeof(conn), &rep, sizeof(rep));
		if (err != 0) {
			device_printf(sc->dev, "playback connect '%s' -> '%s' failed: %d\n",
			    names[i], names[i + 1], err);
			return (err);
		}
		if (i == nitems(found) - 1)
			SOF_DBG(sc, "playback COMP_CONNECT %u -> %u reply_cmd=0x%08x reply_err=%d\n",
			    conn.source_id, conn.sink_id, rep.hdr.cmd, rep.error);
	}
	memset(&cfg, 0, sizeof(cfg));
	cfg.hdr.size = sizeof(cfg);
	cfg.hdr.cmd = SOF_IPC_GLB_DAI_MSG | SOF_IPC_DAI_CONFIG;
	cfg.type = SOF_DAI_INTEL_HDA;
	cfg.dai_index = path[8]->dai_index;
	cfg.flags = SOF_DAI_CONFIG_FLAGS_HW_PARAMS;
	cfg.hda.link_dma_ch = 1;
	cfg.hda.rate = 48000;
	cfg.hda.channels = 2;
	err = sof_ipc_tx(sc, &cfg, sizeof(cfg), &rep, sizeof(rep));
	if (err != 0) {
		device_printf(sc->dev, "playback HDA0.OUT DAI_CONFIG failed: %d\n", err);
		return (err);
	}
	SOF_DBG(sc, "playback HDA0.OUT DAI_CONFIG accepted: type=%u dai_index=%u link_dma_ch=%u reply_cmd=0x%08x reply_err=%d\n",
	    cfg.type, cfg.dai_index, cfg.hda.link_dma_ch, rep.hdr.cmd, rep.error);
	for (i = 9; i < nitems(path); i++) {
		memset(&ready, 0, sizeof(ready));
		ready.hdr.size = sizeof(ready);
		ready.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_PIPE_COMPLETE;
		ready.comp_id = path[i]->comp_id;
		err = sof_ipc_tx(sc, &ready, sizeof(ready), &rep, sizeof(rep));
		if (err != 0) {
			device_printf(sc->dev, "playback PIPE_COMPLETE '%s' failed: %d\n",
			    path[i]->name, err);
			return (err);
		}
		SOF_DBG(sc, "playback PIPE_COMPLETE '%s' accepted\n", path[i]->name);
	}
	sc->play_host_comp_id = path[0]->comp_id;
	sc->play_dai_comp_id = path[8]->comp_id;
	sc->play_dai_index = path[8]->dai_index;
	sc->play_pipe_id = path[0]->pipe_id;
	sc->play_pipe_ready = true;
	SOF_DBG(sc, "playback host '%s' comp=%u pipeline=%u DAI='%s' comp=%u link_dma_ch=%u capture host=%u DAI=%u scheduler=%u\n",
	    path[0]->name, path[0]->comp_id, path[0]->pipe_id,
	    path[8]->name, path[8]->comp_id, cfg.hda.link_dma_ch,
	    sc->dmic_host_comp_id, sc->dmic_dai_comp_id, sc->dmic_pipe_id);
	return (0);
}

void
sof_hda_capture_graph_free(struct sof_softc *sc)
{
	struct sof_ipc_free msg;
	struct sof_ipc_reply reply;
	struct sof_ipc_dai_config cfg;
	unsigned int pass, index;
	int error;

	if (sc->hda_cap_dai_configured) {
		memset(&cfg, 0, sizeof(cfg));
		cfg.hdr.size = sizeof(cfg);
		cfg.hdr.cmd = SOF_IPC_GLB_DAI_MSG | SOF_IPC_DAI_CONFIG;
		cfg.type = SOF_DAI_INTEL_HDA;
		cfg.dai_index = 1;
		cfg.flags = SOF_DAI_CONFIG_FLAGS_HW_FREE;
		cfg.hda.link_dma_ch = UINT32_MAX;
		error = sof_ipc_tx(sc, &cfg, sizeof(cfg), &reply, sizeof(reply));
		if (error != 0) {
			device_printf(sc->dev, "HDA capture DAI HW_FREE failed: %d\n", error);
			return;
		}
		sc->hda_cap_dai_configured = false;
	}
	memset(&msg, 0, sizeof(msg));
	msg.hdr.size = sizeof(msg);
	for (pass = 0; pass < 2; pass++) {
		for (index = sc->hda_cap_count; index > 0; index--) {
			if (sc->hda_cap_ids[index - 1] == 0)
				continue;
			if (sc->hda_cap_is_buffer[index - 1] != (pass == 1))
				continue;
			msg.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | (pass == 0 ?
			    SOF_IPC_TPLG_COMP_FREE : SOF_IPC_TPLG_BUFFER_FREE);
			msg.id = sc->hda_cap_ids[index - 1];
			error = sof_ipc_tx(sc, &msg, sizeof(msg), &reply, sizeof(reply));
			if (error != 0) {
				device_printf(sc->dev, "HDA capture free id=%u failed: %d\n",
				    msg.id, error);
				return;
			}
			sc->hda_cap_ids[index - 1] = 0;
		}
	}
	if (sc->hda_cap_pipe_created) {
		msg.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_PIPE_FREE;
		msg.id = sc->hda_cap_pipe_comp_id;
		error = sof_ipc_tx(sc, &msg, sizeof(msg), &reply, sizeof(reply));
		if (error != 0) {
			device_printf(sc->dev, "HDA capture pipeline free failed: %d\n", error);
			return;
		}
	}
	sc->hda_cap_count = 0;
	sc->hda_cap_pipe_created = false;
	sc->hda_cap_pipe_comp_id = 0;
	sc->hda_cap_host_comp_id = 0;
	sc->hda_cap_dai_comp_id = 0;
	sc->hda_in_pga_comp_id = 0;
}

static int
sof_hda_capture_graph_init(struct sof_softc *sc,
    struct sof_hda_capture_path *path)
{
	struct sof_parsed_widget *widget;
	struct sof_ipc_comp_reply crep;
	struct sof_ipc_reply reply;
	struct sof_ipc_pipe_new pipe;
	struct sof_ipc_pipe_ready ready;
	struct sof_ipc_pipe_comp_connect conn;
	struct sof_ipc_dai_config cfg;
	size_t index, msg_len;
	int error;

	for (index = 0; index < path->count; index++)
		path->widgets[index]->comp_id = 200 + index;
	path->scheduler->comp_id = 250;
	memset(&pipe, 0, sizeof(pipe));
	pipe.hdr.size = sizeof(pipe);
	pipe.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_PIPE_NEW;
	pipe.comp_id = path->scheduler->comp_id;
	pipe.pipeline_id = path->scheduler->pipe_id;
	pipe.sched_id = path->widgets[0]->comp_id;
	pipe.core = path->scheduler->core;
	pipe.period = path->scheduler->sched_period;
	pipe.priority = path->scheduler->sched_priority;
	pipe.period_mips = path->scheduler->sched_mips;
	pipe.frames_per_sched = path->scheduler->sched_frames;
	pipe.xrun_limit_usecs = SOF_TPLG_XRUN_LIMIT_US;
	pipe.time_domain = path->scheduler->sched_time_domain;
	error = sof_ipc_tx(sc, &pipe, sizeof(pipe), &crep, sizeof(crep));
	if (error != 0)
		return (error);
	sc->hda_cap_pipe_created = true;
	sc->hda_cap_pipe_comp_id = pipe.comp_id;
	sc->hda_cap_pipe_id = pipe.pipeline_id;
	for (index = 0; index < path->count; index++) {
		widget = path->widgets[index];
		if (widget->tplg_id == SND_SOC_TPLG_DAPM_BUFFER) {
			struct sof_buffer_new_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.buf.comp, &msg.ext,
			    sizeof(msg.buf), SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_BUFFER_NEW,
			    widget->comp_id, SOF_COMP_BUFFER, widget);
			msg.buf.size = widget->buf_size;
			msg.buf.caps = widget->buf_caps;
			error = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		} else if (widget->tplg_id == SND_SOC_TPLG_DAPM_DAI_IN) {
			struct sof_dai_new_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.dai.comp, &msg.ext,
			    sizeof(msg.dai), SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
			    widget->comp_id, SOF_COMP_DAI, widget);
			msg.dai.config.hdr.size = sizeof(msg.dai.config);
			msg.dai.config.periods_sink = widget->periods_sink;
			msg.dai.config.periods_source = widget->periods_source;
			msg.dai.config.frame_fmt = SOF_IPC_FRAME_S32_LE;
			msg.dai.config.xrun_action = SOF_XRUN_STOP;
			msg.dai.direction = SOF_IPC_STREAM_CAPTURE;
			msg.dai.dai_index = widget->dai_index;
			msg.dai.type = SOF_DAI_INTEL_HDA;
			error = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		} else if (widget->tplg_id == SND_SOC_TPLG_DAPM_AIF_OUT) {
			struct sof_host_new_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.host.comp, &msg.ext,
			    sizeof(msg.host), SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
			    widget->comp_id, SOF_COMP_HOST, widget);
			msg.host.config.hdr.size = sizeof(msg.host.config);
			msg.host.config.periods_sink = widget->periods_sink;
			msg.host.config.periods_source = widget->periods_source;
			msg.host.config.frame_fmt = SOF_IPC_FRAME_S32_LE;
			msg.host.config.xrun_action = SOF_XRUN_STOP;
			msg.host.direction = SOF_IPC_STREAM_CAPTURE;
			error = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		} else if (widget->tplg_id == SND_SOC_TPLG_DAPM_PGA) {
			struct sof_volume_new_msg msg;
			if (widget->has_pga_scale) {
				uint32_t maximum = widget->pga_max;

				if (widget->pga_platform_max != 0)
					maximum = MIN(maximum, widget->pga_platform_max);
				SOF_INFO(sc, "HDA capture PGA '%s' range=%lld..%lld centi-dB step=%u\n",
				    widget->name,
				    (long long)widget->pga_min_db +
				    (long long)widget->pga_min * widget->pga_step_db,
				    (long long)widget->pga_min_db +
				    (long long)maximum * widget->pga_step_db,
				    widget->pga_step_db);
			}
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.vol.comp, &msg.ext,
			    sizeof(msg.vol), SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
			    widget->comp_id, SOF_COMP_VOLUME, widget);
			msg.vol.config.hdr.size = sizeof(msg.vol.config);
			msg.vol.config.periods_sink = widget->periods_sink;
			msg.vol.config.periods_source = widget->periods_source;
			msg.vol.config.frame_fmt = SOF_IPC_FRAME_S32_LE;
			msg.vol.config.xrun_action = SOF_XRUN_STOP;
			msg.vol.channels = 2;
			msg.vol.max_value = sc->dmic_gain_max;
			error = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		} else {
			struct sof_effect_new_msg msg;
			msg_len = sof_init_effect_msg(&msg, widget, SOF_IPC_FRAME_S32_LE);
			error = msg_len == 0 ? EINVAL :
			    sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		}
		if (error != 0) {
			device_printf(sc->dev, "HDA capture widget '%s' failed: %d\n",
			    widget->name, error);
			goto fail;
		}
		sc->hda_cap_ids[sc->hda_cap_count] = widget->comp_id;
		sc->hda_cap_is_buffer[sc->hda_cap_count++] =
		    widget->tplg_id == SND_SOC_TPLG_DAPM_BUFFER;
		if (widget->tplg_id == SND_SOC_TPLG_DAPM_PGA)
			sc->hda_in_pga_comp_id = widget->comp_id;
		SOF_DBG(sc, "HDA capture widget '%s' created comp=%u\n",
		    widget->name, widget->comp_id);
	}
	memset(&conn, 0, sizeof(conn));
	conn.hdr.size = sizeof(conn);
	conn.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_CONNECT;
	for (index = 0; index + 1 < path->count; index++) {
		conn.source_id = path->widgets[index]->comp_id;
		conn.sink_id = path->widgets[index + 1]->comp_id;
		error = sof_ipc_tx(sc, &conn, sizeof(conn), &reply, sizeof(reply));
		if (error != 0)
			goto fail;
	}
	memset(&cfg, 0, sizeof(cfg));
	cfg.hdr.size = sizeof(cfg);
	cfg.hdr.cmd = SOF_IPC_GLB_DAI_MSG | SOF_IPC_DAI_CONFIG;
	cfg.type = SOF_DAI_INTEL_HDA;
	cfg.dai_index = path->widgets[0]->dai_index;
	cfg.flags = SOF_DAI_CONFIG_FLAGS_HW_PARAMS;
	cfg.hda.link_dma_ch = 2;
	cfg.hda.rate = 48000;
	cfg.hda.channels = 2;
	error = sof_ipc_tx(sc, &cfg, sizeof(cfg), &reply, sizeof(reply));
	if (error != 0)
		goto fail;
	sc->hda_cap_dai_configured = true;
	memset(&ready, 0, sizeof(ready));
	ready.hdr.size = sizeof(ready);
	ready.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_PIPE_COMPLETE;
	ready.comp_id = path->scheduler->comp_id;
	error = sof_ipc_tx(sc, &ready, sizeof(ready), &reply, sizeof(reply));
	if (error != 0)
		goto fail;
	sc->hda_cap_dai_comp_id = path->widgets[0]->comp_id;
	sc->hda_cap_host_comp_id = path->widgets[path->count - 1]->comp_id;
	SOF_DBG(sc, "HDA capture PIPE_COMPLETE pipeline=%u reply_err=%d\n",
	    sc->hda_cap_pipe_id, reply.error);
	return (0);
fail:
	sof_hda_capture_graph_free(sc);
	return (error);
}

int
sof_tplg_init(struct sof_softc *sc)
{
	const uint8_t *base = sc->tplg_blob.data;
	size_t total_len = sc->tplg_blob.size;
	size_t off = 0;
	struct sof_parsed_widget *widgets;
	size_t nwidgets = 0;
	struct sof_parsed_widget *dmic_dai = NULL;
	struct sof_parsed_widget *dmic_sched = NULL;
	struct sof_parsed_widget *dmic_host = NULL;
	struct sof_parsed_widget *dmic_buf = NULL;
	struct sof_parsed_widget *dmic_buf_mid = NULL;
	struct sof_parsed_widget *dmic_pga = NULL;
	struct sof_ipc_comp_reply crep;
	struct sof_ipc_reply rep;
	uint32_t next_comp_id = 1;
	uint32_t frame_fmt;
	size_t i, msg_len;
	int err = 0;

	sc->dmic_pga_comp_id = 0;
	sc->hda_cap_count = 0;
	sc->hda_cap_pipe_created = false;
	sc->hda_cap_dai_configured = false;
	sc->hda_cap_host_comp_id = 0;
	sc->hda_cap_dai_comp_id = 0;
	sc->hda_in_pga_comp_id = 0;
	sc->dmic_gain_step_db = 0;
	sc->dmic_gain_max = SOF_TPLG_PGA_MAX_VOL;
	widgets = malloc(sizeof(*widgets) * SOF_MAX_WIDGETS, M_DEVBUF,
	    M_WAITOK | M_ZERO);

	/* Pass 1: Parse all DAPM widgets from topology binary */
	while (off + sizeof(struct snd_soc_tplg_hdr) <= total_len) {
		const struct snd_soc_tplg_hdr *hdr =
		    (const struct snd_soc_tplg_hdr *)(base + off);
		size_t payload_off = off + hdr->size;
		size_t payload_end = payload_off + hdr->payload_size;

		if (hdr->magic != SND_SOC_TPLG_MAGIC || payload_end > total_len) {
			device_printf(sc->dev,
			    "invalid topology header at 0x%zx (magic=0x%08x)\n",
			    off, hdr->magic);
			err = EINVAL;
			goto out;
		}

		if (hdr->type == SND_SOC_TPLG_TYPE_DAPM_WIDGET) {
			size_t woff = payload_off;
			uint32_t c;

			for (c = 0; c < hdr->count && woff < payload_end; c++) {
				const struct snd_soc_tplg_dapm_widget *tw =
				    (const struct snd_soc_tplg_dapm_widget *)(base + woff);
				size_t wend = woff + sizeof(*tw) + tw->priv.size;

				if (wend > payload_end)
					break;

				if (nwidgets < SOF_MAX_WIDGETS) {
					struct sof_parsed_widget *pw = &widgets[nwidgets++];
					strlcpy(pw->name, tw->name, sizeof(pw->name));
					strlcpy(pw->sname, tw->sname, sizeof(pw->sname));
					pw->tplg_id = tw->id;
					pw->pipe_id = hdr->index;
					sof_parse_widget_tokens(pw,
					    base + woff + sizeof(*tw),
					    tw->priv.size);
					if (pw->tplg_id == SND_SOC_TPLG_DAPM_DAI_IN &&
					    pw->dai_type == SOF_DAI_INTEL_HDA)
						SOF_INFO(sc, "HDA capture topology DAI '%s' pipeline=%u index=%u\n",
						    pw->name, pw->pipe_id, pw->dai_index);
					if (pw->tplg_id == SND_SOC_TPLG_DAPM_EFFECT &&
					    pw->effect_type == SOF_PROCESS_EQIIR &&
					    tw->num_kcontrols > 0 &&
					    sof_parse_effect_control(pw, base + wend,
					    payload_end - wend))
						SOF_DBG(sc, "EQIIR topology '%s' pipeline=%u payload=%u bytes\n",
						    pw->name, pw->pipe_id, pw->effect_payload_size);
					if (pw->tplg_id == SND_SOC_TPLG_DAPM_PGA &&
					    tw->num_kcontrols > 0 &&
					    payload_end - wend >= sizeof(struct sof_tplg_mixer_control)) {
						const struct sof_tplg_mixer_control *ctl =
						    (const struct sof_tplg_mixer_control *)(base + wend);
						if (ctl->hdr_size == 204 && ctl->type == 1 &&
						    ctl->tlv_size == 136 && ctl->tlv_type == 1 &&
						    ctl->size >= sizeof(*ctl) &&
						    ctl->size <= payload_end - wend &&
						    ctl->step_db != 0 && ctl->max >= ctl->min) {
							pw->pga_min_db = ctl->min_db;
							pw->pga_step_db = ctl->step_db;
							pw->pga_min = ctl->min;
							pw->pga_max = ctl->max;
							pw->pga_platform_max = ctl->platform_max;
							pw->has_pga_scale = true;
						}
					}

					if (pw->tplg_id == SND_SOC_TPLG_DAPM_DAI_IN &&
					    (pw->dai_type == SOF_DAI_INTEL_DMIC ||
					    strncmp(pw->name, SOF_DMIC_WIDGET_PREFIX,
					    SOF_DMIC_WIDGET_PREFIX_LEN) == 0) &&
					    dmic_dai == NULL) {
						pw->dai_type = SOF_DAI_INTEL_DMIC;
						dmic_dai = pw;
					}
				}

				if (tw->num_kcontrols > 0) {
					while (wend + sizeof(*tw) <= payload_end) {
						const struct snd_soc_tplg_dapm_widget *next =
						    (const struct snd_soc_tplg_dapm_widget *)(base + wend);
						if (next->size == sizeof(*tw) &&
						    next->id > 0 &&
						    next->id <= SND_SOC_TPLG_DAPM_MAX_ID &&
						    next->name[0] >= 0x20 &&
						    next->name[0] < 0x7f)
							break;
						wend += sizeof(uint32_t);
					}
					if (wend + sizeof(*tw) > payload_end)
						wend = payload_end;
				}
				woff = wend;
			}
		}
		off = payload_end;
	}

	if (sof_debug >= 1) {
		struct sof_effect_new_msg msg;
		struct sof_hda_capture_path hda_path;
		int path_error;
		for (i = 0; i < nwidgets; i++) {
			if (widgets[i].tplg_id == SND_SOC_TPLG_DAPM_EFFECT &&
			    widgets[i].effect_type == SOF_PROCESS_EQIIR &&
			    widgets[i].effect_payload_size != 0) {
				msg_len = sof_init_effect_msg(&msg, &widgets[i],
				    SOF_IPC_FRAME_S32_LE);
				SOF_DBG(sc, "EQIIR '%s' IPC3 message size=%zu\n",
				    widgets[i].name, msg_len);
			}
		}
		path_error = sof_find_hda_capture_path(base, total_len, widgets,
		    nwidgets, &hda_path);
		if (path_error == 0)
			SOF_DBG(sc, "HDA capture path pipeline=%u widgets=%zu\n",
			    hda_path.scheduler->pipe_id, hda_path.count);
	}

	if (dmic_dai == NULL) {
		device_printf(sc->dev, "no Intel DMIC DAI found in topology (%zu widgets parsed)\n",
		    nwidgets);
		err = ENOENT;
		goto out;
	}

	/* Pass 2: Extract DMIC DAI hardware parameters from TYPE_DAI section */
	off = 0;
	while (off + sizeof(struct snd_soc_tplg_hdr) <= total_len) {
		const struct snd_soc_tplg_hdr *hdr =
		    (const struct snd_soc_tplg_hdr *)(base + off);
		size_t payload_off = off + hdr->size;
		size_t payload_end = payload_off + hdr->payload_size;

		if (hdr->type == SND_SOC_TPLG_TYPE_DAI ||
		    hdr->type == SND_SOC_TPLG_TYPE_BE_DAI) {
			sof_parse_dai_section(dmic_dai, base + payload_off,
			    hdr->payload_size);
			if (dmic_dai->has_dmic)
				break;
		}
		off = payload_end;
	}

	if (!dmic_dai->has_dmic) {
		device_printf(sc->dev,
		    "DMIC DAI hardware parameters missing from topology\n");
		err = EINVAL;
		goto out;
	}

	for (i = 0; i < nwidgets; i++) {
		if (widgets[i].pipe_id != dmic_dai->pipe_id)
			continue;
		if (widgets[i].tplg_id == SND_SOC_TPLG_DAPM_SCHEDULER)
			dmic_sched = &widgets[i];
		else if (widgets[i].tplg_id == SND_SOC_TPLG_DAPM_AIF_OUT)
			dmic_host = &widgets[i];
		else if (widgets[i].tplg_id == SND_SOC_TPLG_DAPM_BUFFER) {
			if (strcmp(widgets[i].name, "BUF10.0") == 0)
				dmic_buf = &widgets[i];
			else if (strcmp(widgets[i].name, "BUF10.1") == 0)
				dmic_buf_mid = &widgets[i];
		}
		else if (widgets[i].tplg_id == SND_SOC_TPLG_DAPM_PGA)
			dmic_pga = &widgets[i];
	}
	if (dmic_pga != NULL && dmic_pga->has_pga_scale) {
		uint32_t max = dmic_pga->pga_max;
		int64_t min_db, max_db;

		if (dmic_pga->pga_platform_max != 0)
			max = MIN(max, dmic_pga->pga_platform_max);
		min_db = INT64_MAX;
		max_db = INT64_MAX;
		if (max <= 9000 && dmic_pga->pga_min <= 9000 &&
		    dmic_pga->pga_step_db <= 9000) {
			min_db = (int64_t)dmic_pga->pga_min_db +
			    (int64_t)dmic_pga->pga_min * dmic_pga->pga_step_db;
			max_db = (int64_t)dmic_pga->pga_min_db +
			    (int64_t)max * dmic_pga->pga_step_db;
		}
		SOF_INFO(sc, "DMIC PGA '%s' min=%u max=%u platform_max=%u base_db=%d step_db=%u (centi-dB)\n",
		    dmic_pga->name, dmic_pga->pga_min, dmic_pga->pga_max,
		    dmic_pga->pga_platform_max, dmic_pga->pga_min_db,
		    dmic_pga->pga_step_db);
		if (max >= dmic_pga->pga_min && min_db >= -5000 &&
		    max_db <= 4000 && max_db >= min_db) {
			sc->dmic_gain_min_db = (int32_t)min_db;
			sc->dmic_gain_step_db = dmic_pga->pga_step_db;
			sc->dmic_gain_steps = max - dmic_pga->pga_min;
			sc->dmic_gain_max = sof_dmic_db_to_gain((int32_t)max_db);
			SOF_INFO(sc, "DMIC PGA range=%d..%d centi-dB max_q16=0x%08x\n",
			    (int)min_db, (int)max_db, sc->dmic_gain_max);
		} else {
			device_printf(sc->dev, "unsupported DMIC PGA range; using unity maximum\n");
		}
	}

	if (dmic_sched == NULL || dmic_host == NULL || dmic_buf == NULL ||
	    dmic_buf_mid == NULL) {
		device_printf(sc->dev,
		    "incomplete DMIC pipeline %u (sched=%p host=%p buf0=%p buf1=%p)\n",
		    dmic_dai->pipe_id, dmic_sched, dmic_host, dmic_buf,
		    dmic_buf_mid);
		err = EINVAL;
		goto out;
	}

	{
		uint32_t active_mics = 0, p;
		for (p = 0; p < MIN(dmic_dai->dmic.num_pdm_active,
		    SOF_DAI_INTEL_DMIC_NUM_CTRL); p++) {
			if (dmic_dai->dmic.pdm[p].enable_mic_a)
				active_mics++;
			if (dmic_dai->dmic.pdm[p].enable_mic_b)
				active_mics++;
		}
		sc->dmic_channels = (active_mics != 0) ?
		    active_mics : SOF_DEFAULT_CHANNELS;
	}
	sc->dmic_fifo_fs = (dmic_dai->dmic.fifo_fs != 0) ?
	    dmic_dai->dmic.fifo_fs : SOF_DEFAULT_SAMPLE_RATE;
	sc->dmic_fifo_bits = (dmic_dai->dmic.fifo_bits != 0) ?
	    dmic_dai->dmic.fifo_bits : SOF_DEFAULT_SAMPLE_BITS;
	frame_fmt = (sc->dmic_fifo_bits == 32) ?
	    SOF_IPC_FRAME_S32_LE : SOF_IPC_FRAME_S16_LE;

	SOF_INFO(sc, "found DMIC pipeline %u: dai='%s' (idx=%u, fs=%u Hz, bits=%u, ch=%u, pdm=%u) -> buf='%s' (%u B, caps=0x%x) -> host='%s'\n",
	    dmic_dai->pipe_id, dmic_dai->name, dmic_dai->dai_index,
	    sc->dmic_fifo_fs, sc->dmic_fifo_bits, sc->dmic_channels,
	    dmic_dai->dmic.num_pdm_active,
	    dmic_buf->name, dmic_buf->buf_size, dmic_buf->buf_caps,
	    dmic_host->name);

	dmic_host->comp_id = next_comp_id++;
	if (dmic_pga != NULL)
		dmic_pga->comp_id = next_comp_id++;
	dmic_dai->comp_id = next_comp_id++;
	dmic_buf->comp_id = next_comp_id++;
	dmic_buf_mid->comp_id = next_comp_id++;

	/* 1. Create Pipeline Scheduler FIRST (PIPE_NEW) so COMP_NEW binds pipeline */
	{
		struct sof_ipc_pipe_new msg;
		memset(&msg, 0, sizeof(msg));
		dmic_sched->comp_id = dmic_sched->pipe_id;
		msg.hdr.size = sizeof(msg);
		msg.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_PIPE_NEW;
		msg.comp_id = dmic_sched->comp_id;
		msg.pipeline_id = dmic_sched->pipe_id;
		msg.sched_id = dmic_dai->comp_id;
		msg.core = dmic_sched->core;
		msg.period = dmic_sched->sched_period;
		msg.priority = dmic_sched->sched_priority;
		msg.period_mips = dmic_sched->sched_mips;
		msg.frames_per_sched = (dmic_sched->sched_frames != 0) ?
		    dmic_sched->sched_frames :
		    ((sc->dmic_fifo_fs / 1000U) *
		    MAX(1U, dmic_sched->sched_period / 1000U));
		msg.xrun_limit_usecs = SOF_TPLG_XRUN_LIMIT_US;
		msg.time_domain = dmic_sched->sched_time_domain;

		err = sof_ipc_tx(sc, &msg, sizeof(msg), &crep, sizeof(crep));
		if (err != 0)
			goto out;
	}

	/* 2. Instantiate Host Capture Component (COMP_NEW) */
	{
		struct sof_host_new_msg msg;
		memset(&msg, 0, sizeof(msg));
		msg_len = sof_init_comp_hdr(&msg.host.comp, &msg.ext,
		    sizeof(msg.host),
		    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
		    dmic_host->comp_id, SOF_COMP_HOST, dmic_host);
		msg.host.config.hdr.size = sizeof(msg.host.config);
		msg.host.config.periods_sink = (dmic_host->periods_sink != 0) ?
		    dmic_host->periods_sink : SOF_RING_PERIODS;
		msg.host.config.periods_source = dmic_host->periods_source;
		msg.host.config.frame_fmt = frame_fmt;
		msg.host.config.xrun_action = SOF_XRUN_STOP;
		msg.host.direction = SOF_IPC_STREAM_CAPTURE;
		msg.host.no_irq = 0;

		err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		if (err != 0)
			goto out;
	}

	/* 3. Instantiate Optional PGA/Volume Component if present */
	if (dmic_pga != NULL) {
		struct sof_volume_new_msg msg;
		memset(&msg, 0, sizeof(msg));
		msg_len = sof_init_comp_hdr(&msg.vol.comp, &msg.ext,
		    sizeof(msg.vol),
		    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
		    dmic_pga->comp_id, SOF_COMP_VOLUME, dmic_pga);
		msg.vol.config.hdr.size = sizeof(msg.vol.config);
		msg.vol.config.periods_sink = dmic_pga->periods_sink;
		msg.vol.config.periods_source = dmic_pga->periods_source;
		msg.vol.config.frame_fmt = frame_fmt;
		msg.vol.config.xrun_action = SOF_XRUN_STOP;
		msg.vol.channels = sc->dmic_channels;
		msg.vol.max_value = sc->dmic_gain_max;

		err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		if (err != 0)
			goto out;
	}

	/* 4. Instantiate DMIC DAI Component (COMP_NEW) */
	{
		struct sof_dai_new_msg msg;
		memset(&msg, 0, sizeof(msg));
		msg_len = sof_init_comp_hdr(&msg.dai.comp, &msg.ext,
		    sizeof(msg.dai),
		    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_NEW,
		    dmic_dai->comp_id, SOF_COMP_DAI, dmic_dai);
		msg.dai.config.hdr.size = sizeof(msg.dai.config);
		msg.dai.config.periods_sink = dmic_dai->periods_sink;
		msg.dai.config.periods_source = dmic_dai->periods_source;
		msg.dai.config.frame_fmt = frame_fmt;
		msg.dai.config.xrun_action = SOF_XRUN_STOP;
		msg.dai.direction = SOF_IPC_STREAM_CAPTURE;
		msg.dai.dai_index = dmic_dai->dai_index;
		msg.dai.type = SOF_DAI_INTEL_DMIC;

		err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		if (err != 0)
			goto out;
	}

	/* 5. Create Topology Buffer (BUFFER_NEW) & Connect Graph */
	{
		struct sof_buffer_new_msg msg;
		struct sof_ipc_pipe_comp_connect conn;

		memset(&msg, 0, sizeof(msg));
		msg_len = sof_init_comp_hdr(&msg.buf.comp, &msg.ext,
		    sizeof(msg.buf),
		    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_BUFFER_NEW,
		    dmic_buf->comp_id, SOF_COMP_BUFFER, dmic_buf);
		msg.buf.size = dmic_buf->buf_size;
		msg.buf.caps = dmic_buf->buf_caps;
		err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
		if (err != 0)
			goto out;

		if (dmic_pga != NULL) {
			memset(&msg, 0, sizeof(msg));
			msg_len = sof_init_comp_hdr(&msg.buf.comp, &msg.ext,
			    sizeof(msg.buf),
			    SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_BUFFER_NEW,
			    dmic_buf_mid->comp_id, SOF_COMP_BUFFER, dmic_buf_mid);
			msg.buf.size = dmic_buf_mid->buf_size;
			msg.buf.caps = dmic_buf_mid->buf_caps;
			err = sof_ipc_tx(sc, &msg, msg_len, &crep, sizeof(crep));
			if (err != 0)
				goto out;
		}

		memset(&conn, 0, sizeof(conn));
		conn.hdr.size = sizeof(conn);
		conn.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_COMP_CONNECT;

		conn.source_id = dmic_dai->comp_id;
		conn.sink_id = (dmic_pga != NULL) ? dmic_buf_mid->comp_id :
		    dmic_buf->comp_id;
		err = sof_ipc_tx(sc, &conn, sizeof(conn), &rep, sizeof(rep));
		if (err != 0)
			goto out;

		if (dmic_pga != NULL) {
			conn.source_id = dmic_buf_mid->comp_id;
			conn.sink_id = dmic_pga->comp_id;
			err = sof_ipc_tx(sc, &conn, sizeof(conn), &rep, sizeof(rep));
			if (err != 0)
				goto out;

			conn.source_id = dmic_pga->comp_id;
			conn.sink_id = dmic_buf->comp_id;
			err = sof_ipc_tx(sc, &conn, sizeof(conn), &rep, sizeof(rep));
			if (err != 0)
				goto out;
		}

		conn.source_id = dmic_buf->comp_id;
		conn.sink_id = dmic_host->comp_id;
		err = sof_ipc_tx(sc, &conn, sizeof(conn), &rep, sizeof(rep));
		if (err != 0)
			goto out;
	}

	/* 6. Send Intel DMIC Hardware Config (DAI_CONFIG) */
	{
		struct sof_ipc_dai_config cfg;
		memset(&cfg, 0, sizeof(cfg));
		cfg.hdr.size = sizeof(cfg);
		cfg.hdr.cmd = SOF_IPC_GLB_DAI_MSG | SOF_IPC_DAI_CONFIG;
		cfg.type = SOF_DAI_INTEL_DMIC;
		cfg.dai_index = dmic_dai->dai_index;
		cfg.format = SOF_DAI_FMT_PDM;
		cfg.flags = SOF_DAI_CONFIG_FLAGS_HW_PARAMS;
		cfg.dmic = dmic_dai->dmic;

		SOF_DBG(sc, "DMIC DAI config: idx=%u fs=%u bits=%u active=%u micA=%u micB=%u clock=[%u,%u] cfgsize=%zu\n",
		    cfg.dai_index, cfg.dmic.fifo_fs, cfg.dmic.fifo_bits,
		    cfg.dmic.num_pdm_active,
		    cfg.dmic.pdm[0].enable_mic_a,
		    cfg.dmic.pdm[0].enable_mic_b,
		    cfg.dmic.pdmclk_min, cfg.dmic.pdmclk_max,
		    sizeof(cfg));

		err = sof_ipc_tx(sc, &cfg, sizeof(cfg), &rep, sizeof(rep));
		if (err != 0)
			goto out;
	}

	/* 7. Finalize Pipeline (PIPE_COMPLETE) */
	{
		struct sof_ipc_pipe_ready rdy;
		memset(&rdy, 0, sizeof(rdy));
		rdy.hdr.size = sizeof(rdy);
		rdy.hdr.cmd = SOF_IPC_GLB_TPLG_MSG | SOF_IPC_TPLG_PIPE_COMPLETE;
		rdy.comp_id = dmic_sched->comp_id;

		err = sof_ipc_tx(sc, &rdy, sizeof(rdy), &rep, sizeof(rep));
		if (err != 0)
			goto out;
	}

	sc->dmic_host_comp_id = dmic_host->comp_id;
	sc->dmic_pipe_id = dmic_sched->pipe_id;
	sc->dmic_dai_comp_id = dmic_dai->comp_id;
	sc->dmic_dai_index = dmic_dai->dai_index;
	sc->dmic_pga_comp_id = dmic_pga != NULL ? dmic_pga->comp_id : 0;
	sc->dmic_pipe_ready = true;
	if (sc->dmic_pga_comp_id != 0) {
		unsigned left, right;

		mtx_lock(&sc->mtx);
		left = sc->saved_mic_left;
		right = sc->saved_mic_right;
		mtx_unlock(&sc->mtx);
		err = sof_ipc_set_dmic_gain(sc, left, right);
		if (err != 0)
			goto out;
	}

	SOF_INFO(sc, "DMIC capture pipeline configured & ready (pipe=%u, host_comp=%u, dai_comp=%u)\n",
	    sc->dmic_pipe_id, sc->dmic_host_comp_id, sc->dmic_dai_comp_id);

	err = sof_playback_tplg_init(sc, widgets, nwidgets);
	if (err != 0) {
		device_printf(sc->dev, "playback topology setup failed: %d\n", err);
		err = 0;
	}
	if (sc->rec_hda_buf != NULL) {
		struct sof_hda_capture_path path;
		int hda_error;

		hda_error = sof_find_hda_capture_path(base, total_len, widgets,
		    nwidgets, &path);
		if (hda_error == 0)
			hda_error = sof_hda_capture_graph_init(sc, &path);
		if (hda_error == 0)
			hda_error = sof_dsp_hda_capture_start(sc);
		if (hda_error == 0) {
			unsigned left, right;

			mtx_lock(&sc->mtx);
			left = sc->saved_mic_left;
			right = sc->saved_mic_right;
			mtx_unlock(&sc->mtx);
			hda_error = sof_ipc_set_dmic_gain(sc, left, right);
		}
		if (hda_error != 0 && sc->hda_cap_pipe_created) {
			sof_dsp_hda_capture_stop(sc);
			sof_hda_capture_graph_free(sc);
		}
		if (hda_error != 0 && hda_error != ENOENT)
			device_printf(sc->dev, "optional HDA capture graph failed: %d\n",
			    hda_error);
	}

out:
	free(widgets, M_DEVBUF);
	return (err);
}

static void
sof_ipc3_tplg_fini(struct sof_softc *sc)
{
	if (sc->dsp_ready && sc->hda_cap_pipe_created)
		sof_hda_capture_graph_free(sc);
}

const struct sof_ipc_ops sof_ipc3_ops = {
	.tplg_init = sof_tplg_init,
	.tplg_fini = sof_ipc3_tplg_fini,
	.set_capture_gain = sof_ipc_set_dmic_gain,
	.quirks = NULL,
};

