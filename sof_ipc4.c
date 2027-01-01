#ifdef _KERNEL
#include <sys/systm.h>
#include "sof.h"
#else
#include <errno.h>
#include <string.h>
#endif
#include "sof_ipc4.h"

#define TPLG_MAGIC		0x41536F43U
#define TPLG_ABI		5U
#define TPLG_HDR_SIZE		36U
#define TPLG_TYPE_GRAPH		4U
#define TPLG_TYPE_WIDGET	5U
#define TPLG_WIDGET_SIZE	132U
#define TPLG_ROUTE_SIZE		132U
#define TPLG_CTL_HDR_SIZE	204U
#define TPLG_SOF4_MAGIC		0x34464f53U
#define TPLG_SOF_ABI_HDR_SIZE	32U

#define WIDGET_MIXER		3U
#define WIDGET_PGA		4U
#define WIDGET_AIF_IN		11U
#define WIDGET_AIF_OUT		12U
#define WIDGET_DAI_IN		13U
#define WIDGET_DAI_OUT		14U
#define WIDGET_BUFFER		16U
#define WIDGET_SCHEDULER	17U
#define WIDGET_EFFECT		18U

#define TUPLE_UUID		0U
#define TUPLE_STRING		1U
#define TUPLE_SHORT		5U

struct sof_ipc4_widget {
	struct sof_ipc4_module m;
	uint32_t priority, sched_core, lp_mode, period, mix_type;
	int has_uuid, has_node_type;
};

int
sof_ipc4_base_config_request(uint32_t parameter, struct sof_ipc4_request *request)
{
	struct ipc4_module_large_config message;
	struct ipc4_message_request envelope;

	if (request == NULL || (parameter != IPC4_FW_CONFIG &&
	    parameter != IPC4_HW_CONFIG_GET &&
	    parameter != IPC4_MODULES_INFO_GET))
		return (-1);
	memset(&message, 0, sizeof(message));
	message.primary.r.type = SOF_IPC4_MOD_LARGE_CONFIG_GET;
	message.primary.r.msg_tgt = SOF_IPC4_MESSAGE_TARGET_MODULE_MSG;
	message.extension.r.large_param_id = (uint32_t)parameter;
	message.extension.r.init_block = 1;
	message.extension.r.final_block = 1;
	memset(&envelope, 0, sizeof(envelope));
	envelope.primary.dat = message.primary.dat;
	envelope.extension.dat = message.extension.dat;
	request->primary = envelope.primary.dat;
	request->extension = envelope.extension.dat;
	return (0);
}

int
sof_ipc4_module_config_request(const struct sof_ipc4_module *module,
    const struct sof_ipc4_module_config *config,
    struct sof_ipc4_request *request)
{
	struct ipc4_module_large_config message;

	if (module == NULL || config == NULL || request == NULL ||
	    config->data == NULL || config->param_id > 0xff ||
	    config->size > SOF_IPC4_MAILBOX_SIZE)
		return (EINVAL);
	memset(&message, 0, sizeof(message));
	message.primary.r.module_id = module->module_id;
	message.primary.r.instance_id = module->instance_id;
	message.primary.r.type = SOF_IPC4_MOD_LARGE_CONFIG_SET;
	message.primary.r.msg_tgt = SOF_IPC4_MESSAGE_TARGET_MODULE_MSG;
	message.extension.r.large_param_id = config->param_id;
	message.extension.r.init_block = 1;
	message.extension.r.final_block = 1;
	message.extension.r.data_off_size = config->size;
	request->primary = message.primary.dat;
	request->extension = message.extension.dat;
	return (0);
}

int
sof_ipc4_parse_modules(const uint8_t *data, size_t size,
    struct sof_ipc4_fw_module *modules, unsigned max, unsigned *count)
{
	const uint8_t *entry;
	uint32_t n, i;

	if (data == NULL || modules == NULL || count == NULL || size < 4)
		return (EINVAL);
	n = sof_ipc4_read_le32(data);
	if (n == 0 || n > max ||
	    size != 4 + (size_t)n * SOF_IPC4_MODULE_ENTRY_SIZE)
		return (EINVAL);
	for (i = 0; i < n; i++) {
		entry = data + 4 + (size_t)i * SOF_IPC4_MODULE_ENTRY_SIZE;
		memset(&modules[i], 0, sizeof(modules[i]));
		/*
		 * Firmware 2.12 returns manifest entries with the "$AME" tag
		 * intact; the module ID is then the table index.  Newer firmware
		 * replaces the tag with the runtime ID.
		 */
		if (memcmp(entry, "$AME", 4) == 0)
			modules[i].module_id = (uint16_t)i;
		else
			modules[i].module_id =
			    (uint16_t)(entry[0] | entry[1] << 8);
		for (uint32_t j = 0; j < i; j++)
			if (modules[j].module_id == modules[i].module_id)
				return (EINVAL);
		memcpy(modules[i].name, entry + 4, 8);
		memcpy(modules[i].uuid, entry + 12, 16);
		modules[i].type = sof_ipc4_read_le32(entry + 28);
		modules[i].instance_max = (uint16_t)(entry[76] | entry[77] << 8);
	}
	*count = n;
	return (0);
}

static int
sof_ipc4_name(char *out, const uint8_t *in)
{
	if (memchr(in, 0, SOF_IPC4_NAME_SIZE) == NULL)
		return (EINVAL);
	memcpy(out, in, SOF_IPC4_NAME_SIZE);
	return (0);
}

static void
sof_ipc4_word_token(struct sof_ipc4_widget *w, uint32_t token, uint32_t value)
{
	switch (token) {
	case 155: w->m.dai_index = value; break;
	case 156: w->m.direction = value; break;
	case 200: w->period = value; break;
	case 201: w->priority = value; break;
	case 203: w->sched_core = value; break;
	case 207: w->lp_mode = value; break;
	case 260: w->m.curve_type = value; break;
	case 261: w->m.curve_duration = value; break;
	case 262: w->m.gain_init = value; break;
	case 404: w->m.core_id = (uint8_t)(value > 0xff ? 0xff : value); break;
	case 406: w->m.cpc = value; break;
	case 409: w->m.is_pages = value; break;
	case 411: w->m.in_pins = value; break;
	case 412: w->m.out_pins = value; break;
	case 1700: w->mix_type = value; break;
	case 1980:
		w->m.node_type = value;
		w->has_node_type = 1;
		break;
	case 1981: w->m.deep_buffer_ms = value; break;
	}
}

/* One vendor array describes one pin format: tokens 1900.. or 1930... */
static int
sof_ipc4_format_array(struct sof_ipc4_widget *w, const uint8_t *elem,
    uint32_t count)
{
	struct sof_ipc4_format format;
	uint32_t i, token, value, base, seen, channels, valid;
	int output;

	memset(&format, 0, sizeof(format));
	seen = 0;
	output = -1;
	channels = valid = 0;
	for (i = 0; i < count; i++, elem += 8) {
		token = sof_ipc4_read_le32(elem);
		value = sof_ipc4_read_le32(elem + 4);
		if (token == 1970 || token == 1971) {
			format.buffer_size = value;
			seen |= 1U << 9;
			continue;
		}
		if (token < 1900 || token > 1939)
			return (EINVAL);
		base = token >= 1930 ? 1930 : 1900;
		if (output >= 0 && output != (base == 1930))
			return (EINVAL);
		output = base == 1930;
		if (token - base <= 8)
			seen |= 1U << (token - base);
		switch (token - base) {
		case 0: format.rate = value; break;
		case 1: format.depth = value; break;
		case 2: valid = value; break;
		case 3: channels = value; break;
		case 4: format.ch_map = value; break;
		case 5: format.ch_cfg = value; break;
		case 6: format.interleaving = value; break;
		case 7: format.fmt_cfg = value; break;
		case 9: format.pin_index = value; break;
		}
	}
	if (output < 0 || seen != 0x3ffU || channels == 0 || channels > 8 ||
	    format.buffer_size == 0 || (format.fmt_cfg & 0xff) != channels ||
	    ((format.fmt_cfg >> 8) & 0xff) != valid)
		return (EINVAL);
	if (output) {
		w->m.out_formats++;
		if (w->m.out_formats == 1 ||
		    (format.rate == 48000 && channels == 2 && valid == 32 &&
		    format.depth == 32))
			w->m.out = format;
	} else {
		w->m.in_formats++;
		if (w->m.in_formats == 1 ||
		    (format.rate == 48000 && channels == 2 && valid == 32 &&
		    format.depth == 32))
			w->m.in = format;
	}
	return (0);
}

static int
sof_ipc4_widget_tokens(struct sof_ipc4_widget *w, const uint8_t *data,
    size_t size)
{
	const uint8_t *elem;
	uint32_t array_size, type, count, i, token;
	size_t offset, stride;

	for (offset = 0; offset < size; offset += array_size) {
		if (size - offset < 12)
			return (EINVAL);
		array_size = sof_ipc4_read_le32(data + offset);
		type = sof_ipc4_read_le32(data + offset + 4);
		count = sof_ipc4_read_le32(data + offset + 8);
		if (type > TUPLE_SHORT)
			return (EINVAL);
		stride = type == TUPLE_UUID ? 20 : type == TUPLE_STRING ? 48 : 8;
		if (array_size < 12 || array_size > size - offset ||
		    count > (array_size - 12) / stride ||
		    array_size != 12 + count * stride)
			return (EINVAL);
		elem = data + offset + 12;
		if (type != TUPLE_UUID && type != TUPLE_STRING && count != 0) {
			token = sof_ipc4_read_le32(elem);
			if (token >= 1900 && token <= 1971) {
				if (sof_ipc4_format_array(w, elem, count) != 0)
					return (EINVAL);
				continue;
			}
		}
		for (i = 0; i < count; i++, elem += stride) {
			token = sof_ipc4_read_le32(elem);
			if (type == TUPLE_UUID) {
				if (token != 405)
					continue;
				if (w->has_uuid)
					return (EINVAL);
				memcpy(w->m.uuid, elem + 4, 16);
				w->has_uuid = 1;
			} else if (type == TUPLE_STRING) {
				if (token != 154)
					continue;
				if (memchr(elem + 4, 0, sizeof(w->m.dai_type)) == NULL)
					return (EINVAL);
				memcpy(w->m.dai_type, elem + 4, sizeof(w->m.dai_type));
			} else
				sof_ipc4_word_token(w, token,
				    sof_ipc4_read_le32(elem + 4));
		}
	}
	return (0);
}

static void
sof_ipc4_put_le32(uint8_t *out, uint32_t value)
{
	out[0] = (uint8_t)value;
	out[1] = (uint8_t)(value >> 8);
	out[2] = (uint8_t)(value >> 16);
	out[3] = (uint8_t)(value >> 24);
}

static void
sof_ipc4_put_format(uint8_t *out, const struct sof_ipc4_format *format)
{
	sof_ipc4_put_le32(out, format->rate);
	sof_ipc4_put_le32(out + 4, format->depth);
	sof_ipc4_put_le32(out + 8, format->ch_map);
	sof_ipc4_put_le32(out + 12, format->ch_cfg);
	sof_ipc4_put_le32(out + 16, format->interleaving);
	sof_ipc4_put_le32(out + 20, format->fmt_cfg);
}

static void
sof_ipc4_build_param(struct sof_ipc4_module *m)
{
	uint32_t node, dma_size;

	sof_ipc4_put_le32(m->param, m->cpc);
	sof_ipc4_put_le32(m->param + 4, m->in.buffer_size);
	sof_ipc4_put_le32(m->param + 8, m->out.buffer_size);
	sof_ipc4_put_le32(m->param + 12, m->is_pages);
	sof_ipc4_put_format(m->param + 16, &m->in);
	m->param_bytes = SOF_IPC4_BASE_CFG_SIZE;
	if (m->kind == SOF_IPC4_GAIN) {
		/* One peak_volume_config entry applied to all channels. */
		sof_ipc4_put_le32(m->param + 40, UINT32_MAX);
		sof_ipc4_put_le32(m->param + 44, m->gain_init);
		sof_ipc4_put_le32(m->param + 48, m->curve_type);
		sof_ipc4_put_le32(m->param + 56, m->curve_duration);
		m->param_bytes = 64;
	} else if (m->kind <= SOF_IPC4_COPIER_MODULE) {
		sof_ipc4_put_format(m->param + 40, &m->out);
			node = IPC4_INVALID_NODE_ID;
		dma_size = 0;
		if (m->kind != SOF_IPC4_COPIER_MODULE) {
			node = m->node_type << 8;
			/* Buffer sizes describe 1 ms; keep at least two. */
			dma_size = (m->deep_buffer_ms > 2 ? m->deep_buffer_ms : 2) *
			    (m->direction != 0 ? m->out.buffer_size :
			    m->in.buffer_size);
		}
		sof_ipc4_put_le32(m->param + SOF_IPC4_COPIER_NODE_ID_OFFSET, node);
		sof_ipc4_put_le32(m->param + 72, dma_size);
		/* config_length stays zero; gateway blobs are not attached yet. */
		m->param_bytes = SOF_IPC4_COPIER_CFG_SIZE;
	}
}

int
sof_ipc4_tdfb_prepare(struct sof_ipc4_module *m)
{
	size_t offset, size;

	if (m == NULL || m->kind != SOF_IPC4_PROCESS ||
	    m->in_pins != 1 || m->out_pins != 1 ||
	    m->in_formats == 0 || m->out_formats == 0 ||
	    m->in.pin_index >= m->in_pins || m->out.pin_index >= m->out_pins ||
	    m->param_bytes != SOF_IPC4_BASE_CFG_SIZE)
		return (EINVAL);
	size = sizeof(struct ipc4_base_module_extended_cfg) +
	    sizeof(struct ipc4_input_pin_format) +
	    sizeof(struct ipc4_output_pin_format);
	if (size > sizeof(m->init_extra))
		return (EINVAL);
	memset(m->init_extra, 0, size);
	memcpy(m->init_extra, m->param, m->param_bytes);
	sof_ipc4_put_le32(m->init_extra + SOF_IPC4_BASE_CFG_SIZE,
	    m->in_pins | (m->out_pins << 16));
	offset = sizeof(struct ipc4_base_module_extended_cfg);
	sof_ipc4_put_le32(m->init_extra + offset, m->in.pin_index);
	sof_ipc4_put_le32(m->init_extra + offset + 4, m->in.buffer_size);
	sof_ipc4_put_format(m->init_extra + offset + 8, &m->in);
	offset += sizeof(struct ipc4_input_pin_format);
	sof_ipc4_put_le32(m->init_extra + offset, m->out.pin_index);
	sof_ipc4_put_le32(m->init_extra + offset + 4, m->out.buffer_size);
	sof_ipc4_put_format(m->init_extra + offset + 8, &m->out);
	m->init_extra_bytes = (uint16_t)size;
	return (0);
}

int
sof_ipc4_copier_set_gateway_config(struct sof_ipc4_module *module,
    const void *config, size_t size)
{
	const size_t data_offset = 80;

	if (module == NULL || config == NULL || size == 0 || (size & 3U) != 0 ||
	    module->kind != SOF_IPC4_COPIER_DAI ||
	    module->param_bytes != SOF_IPC4_COPIER_CFG_SIZE ||
	    size > sizeof(module->init_extra) - data_offset)
		return (EINVAL);
	memcpy(module->init_extra, module->param, data_offset);
	sof_ipc4_put_le32(module->init_extra + 76, (uint32_t)(size / 4));
	memcpy(module->init_extra + data_offset, config, size);
	module->init_extra_bytes = (uint16_t)(data_offset + size);
	return (0);
}

int
sof_ipc4_copier_set_gateway_node(struct sof_ipc4_module *module,
	unsigned index, unsigned dma_type)
{
	if (module == NULL || index > 0xff ||
	    dma_type > 0x1f ||
	    (module->kind != SOF_IPC4_COPIER_HOST &&
	    module->kind != SOF_IPC4_COPIER_DAI) ||
	    module->param_bytes != SOF_IPC4_COPIER_CFG_SIZE)
		return (EINVAL);
	module->param[SOF_IPC4_COPIER_NODE_ID_OFFSET] = (uint8_t)index;
	module->param[SOF_IPC4_COPIER_NODE_ID_OFFSET + 1] =
	    (uint8_t)dma_type;
	module->param[SOF_IPC4_COPIER_NODE_ID_OFFSET + 2] = 0;
	module->param[SOF_IPC4_COPIER_NODE_ID_OFFSET + 3] = 0;
	return (0);
}

int
sof_ipc4_copier_set_dma_index(struct sof_ipc4_module *module, unsigned index)
{
	return (sof_ipc4_copier_set_gateway_node(module, index,
	    module != NULL && module->kind == SOF_IPC4_COPIER_DAI ?
	    ipc4_hda_link_output_class : ipc4_hda_host_output_class));
}

static int
sof_ipc4_add_pipeline(struct sof_ipc4_tplg *tplg,
	const struct sof_ipc4_widget *w, uint32_t index)
{
	uint32_t core;
	core = w->sched_core != 0 ? w->sched_core : w->m.core_id;
	if (tplg->pipeline_count == IPC4_MAX_PPL_COUNT || index >= 0xff ||
		w->priority > 7 || core > 15 || w->lp_mode > 1)
		return (EINVAL);
	for (unsigned i = 0; i < tplg->pipeline_count; i++)
		if (tplg->pipelines[i].id == index)
			return (EINVAL);
	struct sof_ipc4_pipeline *p = &tplg->pipelines[tplg->pipeline_count++];
	memcpy(p->name, w->m.name, sizeof(p->name));
	p->id = (uint8_t)index;
	p->priority = (uint8_t)w->priority;
	p->core_id = (uint8_t)core;
	p->lp_mode = (uint8_t)w->lp_mode;
	p->period_us = w->period != 0 ? w->period : 1000;
	return (0);
}

static int
sof_ipc4_add_module(struct sof_ipc4_tplg *tplg, struct sof_ipc4_widget *w,
	uint32_t widget_id, uint32_t index, const struct sof_ipc4_fw_module *fw,
	unsigned fw_count, const char **reason)
{
	static const uint8_t tdfb_uuid[16] = {
		0x49, 0x17, 0x51, 0xdd, 0xfa, 0xd9, 0x5c, 0x45,
		0xb3, 0xa7, 0x13, 0x58, 0x56, 0x93, 0xf1, 0xaf
	};
	struct sof_ipc4_module *m;
	unsigned i, instance;
	if (tplg->module_count == SOF_IPC4_MAX_MODULES || index >= 0xff ||
		w->m.core_id > 15 || w->m.in_formats == 0) {
		*reason = "module limits or missing input format";
		return (EINVAL);
	}
	switch (widget_id) {
	case WIDGET_AIF_IN:
	case WIDGET_AIF_OUT:
		w->m.kind = SOF_IPC4_COPIER_HOST;
		break;
	case WIDGET_DAI_IN:
	case WIDGET_DAI_OUT:
		w->m.kind = SOF_IPC4_COPIER_DAI;
		break;
	case WIDGET_BUFFER:
		w->m.kind = SOF_IPC4_COPIER_MODULE;
		break;
	case WIDGET_PGA:
		w->m.kind = SOF_IPC4_GAIN;
		break;
	case WIDGET_MIXER:
		if (w->mix_type > 1) {
			*reason = "unknown mixer type";
			return (EINVAL);
		}
		w->m.kind = w->mix_type == 0 ? SOF_IPC4_MIXIN : SOF_IPC4_MIXOUT;
		break;
	case WIDGET_EFFECT:
		w->m.kind = SOF_IPC4_PROCESS;
		break;
	default:
		*reason = "unsupported module widget type";
		return (EINVAL);
	}
	if ((w->m.kind <= SOF_IPC4_COPIER_MODULE && w->m.out_formats == 0) ||
		((w->m.kind == SOF_IPC4_COPIER_HOST ||
		w->m.kind == SOF_IPC4_COPIER_DAI) &&
		(!w->has_node_type || w->m.node_type > 0x1f ||
		w->m.deep_buffer_ms > 1000 || w->m.in.buffer_size > 65536 ||
		w->m.out.buffer_size > 65536))) {
		*reason = "incomplete copier";
		return (EINVAL);
	}
	if (w->m.out_formats == 0)
		w->m.out = w->m.in;
	for (i = 0; i < fw_count; i++)
		if (memcmp(fw[i].uuid, w->m.uuid, 16) == 0)
			break;
	if (i == fw_count) {
		*reason = "module UUID not present in firmware";
		return (ENOENT);
	}
	w->m.module_id = fw[i].module_id;
	w->m.fw_type = fw[i].type;
	memcpy(w->m.fw_name, fw[i].name, sizeof(w->m.fw_name));
	instance = 0;
	for (unsigned j = 0; j < tplg->module_count; j++) {
		if (strcmp(tplg->modules[j].name, w->m.name) == 0) {
			*reason = "duplicate widget name";
			return (EINVAL);
		}
		if (tplg->modules[j].module_id == w->m.module_id)
			instance++;
	}
	if (fw[i].instance_max != 0 && instance >= fw[i].instance_max) {
		*reason = "module instance limit exceeded";
		return (EINVAL);
	}
	w->m.instance_id = (uint8_t)instance;
	w->m.pipeline_id = (uint8_t)index;
	m = &tplg->modules[tplg->module_count];
	*m = w->m;
	sof_ipc4_build_param(m);
	if (m->kind == SOF_IPC4_PROCESS &&
	    memcmp(m->uuid, tdfb_uuid, sizeof(tdfb_uuid)) == 0 &&
	    sof_ipc4_tdfb_prepare(m) != 0) {
		*reason = "invalid TDFB pin formats";
		return (EINVAL);
	}
	tplg->module_count++;
	return (0);
}

static int
sof_ipc4_parse_controls(const uint8_t *data, size_t end, size_t *offset,
    uint32_t count, uint32_t widget_id, struct sof_ipc4_widget *w)
{
	struct sof_ipc4_module_config *config;
	const uint8_t *priv;
	uint32_t type, fixed, private_size, i;

	for (i = 0; i < count; i++) {
		if (end - *offset < TPLG_CTL_HDR_SIZE + 4 ||
		    sof_ipc4_read_le32(data + *offset) != TPLG_CTL_HDR_SIZE)
			return (EINVAL);
		type = sof_ipc4_read_le32(data + *offset + 4);
		fixed = type == 1 ? 360 : type == 2 ? 240 : type == 3 ? 1764 : 0;
		if (fixed == 0 || end - *offset < fixed ||
		    sof_ipc4_read_le32(data + *offset + TPLG_CTL_HDR_SIZE) != fixed)
			return (EINVAL);
		private_size = sof_ipc4_read_le32(data + *offset + fixed - 4);
		if (private_size > end - *offset - fixed)
			return (EINVAL);
		if (widget_id == WIDGET_EFFECT && type == 2 && private_size != 0) {
			priv = data + *offset + fixed;
			if (private_size < TPLG_SOF_ABI_HDR_SIZE ||
			    sof_ipc4_read_le32(priv) != TPLG_SOF4_MAGIC ||
			    sof_ipc4_read_le32(priv + 4) > 0xff ||
			    sof_ipc4_read_le32(priv + 8) !=
			    private_size - TPLG_SOF_ABI_HDR_SIZE ||
			    w->m.config_count == SOF_IPC4_MAX_CONFIGS)
				return (EINVAL);
			config = &w->m.configs[w->m.config_count++];
			config->param_id = sof_ipc4_read_le32(priv + 4);
			config->size = sof_ipc4_read_le32(priv + 8);
			config->data = priv + TPLG_SOF_ABI_HDR_SIZE;
		}
		*offset += fixed + private_size;
	}
	return (0);
}

static int
sof_ipc4_parse_widgets(const uint8_t *data, size_t offset, size_t end,
    uint32_t count, uint32_t index, const struct sof_ipc4_fw_module *fw,
    unsigned fw_count, struct sof_ipc4_tplg *tplg, const char **reason)
{
	struct sof_ipc4_widget w;
	uint32_t widget_id, controls, private_size, i;
	int error;

	for (i = 0; i < count; i++) {
		*reason = "truncated widget";
		if (end - offset < TPLG_WIDGET_SIZE ||
		    sof_ipc4_read_le32(data + offset) != TPLG_WIDGET_SIZE)
			return (EINVAL);
		memset(&w, 0, sizeof(w));
		w.m.gain_init = 0x7fffffffU;
		widget_id = sof_ipc4_read_le32(data + offset + 4);
		if (sof_ipc4_name(w.m.name, data + offset + 8) != 0)
			return (EINVAL);
		controls = sof_ipc4_read_le32(data + offset + 124);
		private_size = sof_ipc4_read_le32(data + offset + 128);
		offset += TPLG_WIDGET_SIZE;
		if (private_size > end - offset)
			return (EINVAL);
		*reason = "bad widget token array";
		if (sof_ipc4_widget_tokens(&w, data + offset, private_size) != 0)
			return (EINVAL);
		offset += private_size;
		*reason = "bad widget kcontrol";
		if (sof_ipc4_parse_controls(data, end, &offset, controls,
		    widget_id, &w) != 0)
			return (EINVAL);
		if (widget_id == WIDGET_SCHEDULER) {
			*reason = "bad pipeline";
			error = sof_ipc4_add_pipeline(tplg, &w, index);
		} else if (w.has_uuid) {
			error = sof_ipc4_add_module(tplg, &w, widget_id, index, fw,
			    fw_count, reason);
		} else
			error = 0;
		if (error != 0)
			return (error);
	}
	*reason = "widget section size mismatch";
	return (offset == end ? 0 : EINVAL);
}

static unsigned
sof_ipc4_find_module(const struct sof_ipc4_tplg *tplg, const char *name)
{
	unsigned i;

	for (i = 0; i < tplg->module_count; i++)
		if (strcmp(tplg->modules[i].name, name) == 0)
			break;
	return (i);
}

int
sof_ipc4_order_bindings(const struct sof_ipc4_tplg *tplg,
    const uint8_t *selected, uint8_t *order, unsigned *count)
{
	uint8_t incoming[SOF_IPC4_MAX_MODULES];
	uint8_t visited[SOF_IPC4_MAX_MODULES];
	unsigned i, node, edges, emitted;
	const struct sof_ipc4_binding *binding;

	if (tplg == NULL || selected == NULL || order == NULL || count == NULL ||
	    tplg->module_count > SOF_IPC4_MAX_MODULES ||
	    tplg->binding_count > SOF_IPC4_MAX_BINDINGS)
		return (EINVAL);
	memset(incoming, 0, sizeof(incoming));
	memset(visited, 0, sizeof(visited));
	edges = emitted = 0;
	for (i = 0; i < tplg->binding_count; i++) {
		binding = &tplg->bindings[i];
		if (binding->src >= tplg->module_count ||
		    binding->dst >= tplg->module_count)
			return (EINVAL);
		if (selected[binding->src] && selected[binding->dst]) {
			incoming[binding->dst]++;
			edges++;
		}
	}
	for (;;) {
		for (node = 0; node < tplg->module_count; node++)
			if (selected[node] && !visited[node] && incoming[node] == 0)
				break;
		if (node == tplg->module_count)
			break;
		visited[node] = 1;
		for (i = 0; i < tplg->binding_count; i++) {
			binding = &tplg->bindings[i];
			if (binding->src == node && selected[binding->dst]) {
				order[emitted++] = (uint8_t)i;
				incoming[binding->dst]--;
			}
		}
	}
	if (emitted != edges)
		return (EINVAL);
	*count = emitted;
	return (0);
}

/* Queues are numbered per module in graph order. */
static int
sof_ipc4_parse_routes(const uint8_t *data, size_t offset, size_t end,
    uint32_t count, struct sof_ipc4_tplg *tplg, const char **reason)
{
	char sink[SOF_IPC4_NAME_SIZE], source[SOF_IPC4_NAME_SIZE];
	struct sof_ipc4_binding *b;
	unsigned src, dst, src_queue, dst_queue, j;
	uint32_t i;

	*reason = "graph section size mismatch";
	if (count > (end - offset) / TPLG_ROUTE_SIZE ||
	    end - offset != (size_t)count * TPLG_ROUTE_SIZE)
		return (EINVAL);
	for (i = 0; i < count; i++, offset += TPLG_ROUTE_SIZE) {
		*reason = "unterminated route name";
		if (sof_ipc4_name(sink, data + offset) != 0 ||
		    sof_ipc4_name(source, data + offset + 88) != 0)
			return (EINVAL);
		src = sof_ipc4_find_module(tplg, source);
		dst = sof_ipc4_find_module(tplg, sink);
		if (src == tplg->module_count || dst == tplg->module_count) {
			tplg->skipped_routes++;
			continue;
		}
		src_queue = dst_queue = 0;
		for (j = 0; j < tplg->binding_count; j++) {
			src_queue += tplg->bindings[j].src == src;
			dst_queue += tplg->bindings[j].dst == dst;
		}
		*reason = "binding or queue limit exceeded";
		if (tplg->binding_count == SOF_IPC4_MAX_BINDINGS || src == dst ||
		    src_queue >= (1U << SOF_IPC4_SRC_QUEUE_ID_BITFIELD_SIZE) ||
		    dst_queue >= (1U << SOF_IPC4_DST_QUEUE_ID_BITFIELD_SIZE) ||
		    (tplg->modules[src].out_pins != 0 &&
		    src_queue >= tplg->modules[src].out_pins) ||
		    (tplg->modules[dst].in_pins != 0 &&
		    dst_queue >= tplg->modules[dst].in_pins))
			return (EINVAL);
		b = &tplg->bindings[tplg->binding_count++];
		b->src = (uint8_t)src;
		b->dst = (uint8_t)dst;
		b->src_queue = (uint8_t)src_queue;
		b->dst_queue = (uint8_t)dst_queue;
	}
	return (0);
}

/* The topology has no mem_pages token, so estimate it from the modules. */
static int
sof_ipc4_finish_pipelines(struct sof_ipc4_tplg *tplg, const char **reason)
{
	const struct sof_ipc4_module *m;
	struct sof_ipc4_pipeline *p;
	uint64_t pages, bytes;
	unsigned i, j, used;

	*reason = "no pipelines or modules";
	if (tplg->pipeline_count == 0 || tplg->module_count == 0)
		return (EINVAL);
	used = 0;
	for (i = 0; i < tplg->pipeline_count; i++) {
		p = &tplg->pipelines[i];
		pages = bytes = 0;
		for (j = 0; j < tplg->module_count; j++) {
			m = &tplg->modules[j];
			if (m->pipeline_id != p->id)
				continue;
			used++;
			pages += m->is_pages;
			bytes += (uint64_t)m->in.buffer_size + m->out.buffer_size;
		}
		pages += (bytes + 4095) / 4096;
		*reason = "pipeline memory estimate out of range";
		if (pages > 0x7ff)
			return (EINVAL);
		p->mem_pages = pages != 0 ? (uint32_t)pages : 1;
	}
	*reason = "module without pipeline";
	return (used == tplg->module_count ? 0 : EINVAL);
}

int
sof_ipc4_tplg_parse(const void *blob, size_t size,
    const struct sof_ipc4_fw_module *fw, unsigned fw_count,
    struct sof_ipc4_tplg *tplg, const char **reason)
{
	const uint8_t *data = blob;
	uint32_t type, payload, index, count;
	size_t offset, start;
	int error;

	if (reason == NULL)
		return (EINVAL);
	*reason = "invalid arguments";
	if (data == NULL || fw == NULL || tplg == NULL || size == 0)
		return (EINVAL);
	memset(tplg, 0, sizeof(*tplg));
	for (offset = 0; offset < size; offset = start + payload) {
		*reason = "bad section header";
		if (size - offset < TPLG_HDR_SIZE ||
		    sof_ipc4_read_le32(data + offset) != TPLG_MAGIC ||
		    sof_ipc4_read_le32(data + offset + 4) != TPLG_ABI ||
		    sof_ipc4_read_le32(data + offset + 16) != TPLG_HDR_SIZE)
			return (EINVAL);
		type = sof_ipc4_read_le32(data + offset + 12);
		payload = sof_ipc4_read_le32(data + offset + 24);
		index = sof_ipc4_read_le32(data + offset + 28);
		count = sof_ipc4_read_le32(data + offset + 32);
		start = offset + TPLG_HDR_SIZE;
		if (payload > size - start)
			return (EINVAL);
		error = 0;
		if (type == TPLG_TYPE_WIDGET)
			error = sof_ipc4_parse_widgets(data, start, start + payload,
			    count, index, fw, fw_count, tplg, reason);
		else if (type == TPLG_TYPE_GRAPH)
			error = sof_ipc4_parse_routes(data, start, start + payload,
			    count, tplg, reason);
		if (error != 0)
			return (error);
	}
	error = sof_ipc4_finish_pipelines(tplg, reason);
	if (error == 0)
		*reason = NULL;
	return (error);
}

#ifdef _KERNEL
void
sof_ipc4_intr(struct sof_softc *sc, bool from_irq)
{
	uint32_t primary, extension, size, acknowledge;
	bus_size_t bar_size;
	struct ipc4_message_reply reply;
	struct ipc4_message_request request;
	struct ipc4_module_large_config config, request_config;

	mtx_lock(&sc->ipc_mtx);
	if (atomic_load_acq_int(&sc->ipc4_irq_armed) == 0) {
		mtx_unlock(&sc->ipc_mtx);
		return;
	}
	primary = sof_dsp_read4(sc, SOF_IPC4_HIPCTDR);
	acknowledge = sof_dsp_read4(sc, SOF_IPC4_HIPCIDA);
	if (from_irq && ((primary != UINT32_MAX &&
	    (primary & SOF_DSP_IPC_BUSY) != 0) ||
	    (acknowledge != UINT32_MAX && (acknowledge & SOF_DSP_IPC_DONE) != 0)))
		atomic_add_int(&sc->ipc4_irq_count, 1);
	if (primary != UINT32_MAX && (primary & SOF_DSP_IPC_BUSY) != 0) {
		extension = sof_dsp_read4(sc, SOF_IPC4_HIPCTDD);
		primary &= ~SOF_DSP_IPC_BUSY;
		switch (sof_ipc4_classify(primary)) {
		case SOF_IPC4_MESSAGE_FW_READY:
			sc->ipc4_fw_ready = true;
			cv_broadcast(&sc->ipc4_cv);
			break;
		case SOF_IPC4_MESSAGE_REPLY:
			if (!sc->ipc4_in_flight || sc->ipc4_reply_done)
				break;
			sc->ipc4_reply_primary = primary;
			sc->ipc4_reply_ext = extension;
			sc->ipc4_reply_size = 0;
			sc->ipc4_reply_error = 0;
			reply.primary.dat = primary;
			request.primary.dat = sc->ipc4_request_primary;
			sc->ipc4_reply_status = reply.primary.r.status;
			if (reply.primary.r.msg_tgt != request.primary.r.msg_tgt ||
			    reply.primary.r.type != request.primary.r.type) {
				sc->ipc4_reply_error = EPROTO;
			} else if (reply.primary.r.status != IPC4_SUCCESS) {
				sc->ipc4_reply_error = EIO;
			} else if (request.primary.r.msg_tgt ==
			    SOF_IPC4_MESSAGE_TARGET_MODULE_MSG &&
			    request.primary.r.type == SOF_IPC4_MOD_LARGE_CONFIG_GET) {
				request_config.extension.dat = sc->ipc4_request_ext;
				config.extension.dat = extension;
				if (config.extension.r.large_param_id !=
				    request_config.extension.r.large_param_id ||
				    config.extension.r.final_block == 0)
					sc->ipc4_reply_error = EPROTO;
				else {
					size = config.extension.r.data_off_size;
					bar_size = rman_get_size(sc->dsp_res);
					if (size > sizeof(sc->ipc4_reply_data) ||
					    sc->ipc_outbox_off > bar_size ||
					    size > bar_size - sc->ipc_outbox_off)
						sc->ipc4_reply_error = EMSGSIZE;
					else {
						bus_read_region_1(sc->dsp_res, sc->ipc_outbox_off,
						    sc->ipc4_reply_data, size);
						sc->ipc4_reply_size = size;
					}
				}
			} else {
				sc->ipc4_reply_size = 0;
			}
			sc->ipc4_reply_done = true;
			cv_broadcast(&sc->ipc4_cv);
			break;
		default:
			SOF_DBG(sc, "IPC4 notification primary=0x%08x extension=0x%08x\n",
			    primary, extension);
			break;
		}
		sof_dsp_write4(sc, SOF_IPC4_HIPCTDR, SOF_DSP_IPC_BUSY);
		sof_dsp_write4(sc, SOF_IPC4_HIPCTDA, SOF_DSP_IPC_DONE);
	}
	if (acknowledge != UINT32_MAX && (acknowledge & SOF_DSP_IPC_DONE) != 0)
		sof_dsp_write4(sc, SOF_IPC4_HIPCIDA, SOF_DSP_IPC_DONE);
	mtx_unlock(&sc->ipc_mtx);
}

int
sof_ipc4_wait_ready(struct sof_softc *sc)
{
	unsigned int start;
	int error;

	start = (unsigned int)ticks;
	for (;;) {
		sof_ipc4_intr(sc, false);
		mtx_lock(&sc->ipc_mtx);
		if (sc->ipc4_fw_ready) {
			mtx_unlock(&sc->ipc_mtx);
			return (0);
		}
		if ((unsigned int)ticks - start >= 2U * (unsigned int)hz) {
			mtx_unlock(&sc->ipc_mtx);
			return (ETIMEDOUT);
		}
		error = cv_timedwait(&sc->ipc4_cv, &sc->ipc_mtx, MAX(1, hz / 100));
		mtx_unlock(&sc->ipc_mtx);
		if (error != 0 && error != EWOULDBLOCK)
			return (error);
	}
}

int
sof_ipc4_tx(struct sof_softc *sc, uint32_t primary, uint32_t extension,
    const void *tx_data, size_t tx_bytes, void *rx_data, size_t rx_max,
    size_t *rx_bytes)
{
	bus_size_t bar_size;
	unsigned int start;
	int error;

	if (rx_bytes == NULL || (tx_bytes != 0 && tx_data == NULL) ||
	    (rx_max != 0 && rx_data == NULL) || tx_bytes > 4096 ||
	    (primary & SOF_DSP_IPC_BUSY) != 0)
		return (EINVAL);
	{
		struct ipc4_message_request request;
		request.primary.dat = primary;
		if (request.primary.r.rsp != SOF_IPC4_MESSAGE_DIR_MSG_REQUEST)
			return (EINVAL);
	}
	*rx_bytes = 0;
	mtx_lock(&sc->ipc_mtx);
	start = (unsigned int)ticks;
	while (sc->ipc4_in_flight && !sc->ipc4_poisoned) {
		if ((unsigned int)ticks - start >= (unsigned int)hz) {
			error = ETIMEDOUT;
			goto out;
		}
		error = cv_timedwait(&sc->ipc4_cv, &sc->ipc_mtx, MAX(1, hz / 100));
		if (error != 0 && error != EWOULDBLOCK)
			goto out;
	}
	if (!sc->ipc4_fw_ready || sc->ipc4_poisoned) {
		error = EBUSY;
		goto out;
	}
	bar_size = rman_get_size(sc->dsp_res);
	if (sc->ipc_inbox_off > bar_size || tx_bytes > bar_size - sc->ipc_inbox_off) {
		error = EMSGSIZE;
		goto out;
	}
	if (sof_dsp_read4(sc, SOF_IPC4_HIPCIDR) == UINT32_MAX) {
		error = EIO;
		goto out;
	}
	if ((sof_dsp_read4(sc, SOF_IPC4_HIPCIDR) & SOF_DSP_IPC_BUSY) != 0) {
		error = EBUSY;
		goto out;
	}
	sc->ipc4_in_flight = true;
	sc->ipc4_reply_done = false;
	sc->ipc4_request_primary = primary;
	sc->ipc4_request_ext = extension;
	if (tx_bytes != 0)
		bus_write_region_1(sc->dsp_res, sc->ipc_inbox_off, tx_data, tx_bytes);
	sof_dsp_write4(sc, SOF_IPC4_HIPCIDD, extension);
	sof_dsp_write4(sc, SOF_IPC4_HIPCIDR, primary | SOF_DSP_IPC_BUSY);
	start = (unsigned int)ticks;
	error = 0;
	while (!sc->ipc4_reply_done && error == 0) {
		if ((unsigned int)ticks - start >= 2U * (unsigned int)hz) {
			error = ETIMEDOUT;
			break;
		}
		error = cv_timedwait(&sc->ipc4_cv, &sc->ipc_mtx, MAX(1, hz / 100));
		if (error == EWOULDBLOCK)
			error = 0;
		mtx_unlock(&sc->ipc_mtx);
		sof_ipc4_intr(sc, false);
		mtx_lock(&sc->ipc_mtx);
	}
	if (error != 0) {
		sc->ipc4_poisoned = true;
		error = ETIMEDOUT;
	} else if ((error = sc->ipc4_reply_error) == 0) {
		if (sc->ipc4_reply_size > rx_max) {
			error = EMSGSIZE;
		} else {
			*rx_bytes = sc->ipc4_reply_size;
			if (*rx_bytes != 0)
				memcpy(rx_data, sc->ipc4_reply_data, *rx_bytes);
		}
	}
	if (error == EPROTO)
		sc->ipc4_poisoned = true;
	sc->ipc4_in_flight = false;
	cv_broadcast(&sc->ipc4_cv);
out:
	mtx_unlock(&sc->ipc_mtx);
	return (error);
}

static int
sof_ipc4_query_config(struct sof_softc *sc, uint32_t parameter)
{
	struct sof_ipc4_request request;
	struct sof_ipc4_tlv tlv;
	uint8_t *data;
	size_t size, offset;
	unsigned count;
	int error, next;

	if (sof_ipc4_base_config_request(parameter, &request) != 0)
		return (EINVAL);
	data = malloc(sizeof(sc->ipc4_reply_data), M_DEVBUF, M_WAITOK);
	error = sof_ipc4_tx(sc, request.primary, request.extension, NULL, 0,
	    data, sizeof(sc->ipc4_reply_data), &size);
	if (error != 0)
		goto out;
	offset = 0;
	count = 0;
	while ((next = sof_ipc4_tlv_next(data, size, &offset, &tlv)) > 0) {
		count++;
		if (parameter == IPC4_FW_CONFIG && tlv.type == IPC4_DSP_PROPERTIES &&
		    tlv.length == 8) {
			SOF_INFO(sc, "IPC4 FW_CONFIG version=%u.%u.%u.%u\n",
			    (unsigned)(tlv.data[0] | tlv.data[1] << 8),
			    (unsigned)(tlv.data[2] | tlv.data[3] << 8),
			    (unsigned)(tlv.data[4] | tlv.data[5] << 8),
			    (unsigned)(tlv.data[6] | tlv.data[7] << 8));
		} else if (tlv.length == sizeof(uint32_t)) {
			SOF_INFO(sc, "IPC4 %s_CONFIG type=%u value=%u\n",
			    parameter == IPC4_FW_CONFIG ? "FW" : "HW",
			    tlv.type, sof_ipc4_read_le32(tlv.data));
		}
	}
	if (next < 0 || count == 0) {
		error = EPROTO;
		goto out;
	}
	SOF_INFO(sc, "IPC4 %s_CONFIG: %zu bytes, %u TLVs\n",
	    parameter == IPC4_FW_CONFIG ? "FW" : "HW", size, count);
out:
	free(data, M_DEVBUF);
	return (error);
}

static int
sof_ipc4_query_modules(struct sof_softc *sc, struct sof_ipc4_fw_module *modules,
    unsigned *count)
{
	struct sof_ipc4_request request;
	uint8_t *data;
	size_t size;
	int error;

	if (sof_ipc4_base_config_request(IPC4_MODULES_INFO_GET, &request) != 0)
		return (EINVAL);
	data = malloc(sizeof(sc->ipc4_reply_data), M_DEVBUF, M_WAITOK);
	error = sof_ipc4_tx(sc, request.primary, request.extension, NULL, 0,
	    data, sizeof(sc->ipc4_reply_data), &size);
	if (error == 0)
		error = sof_ipc4_parse_modules(data, size, modules,
		    SOF_IPC4_MAX_FW_MODULES, count);
	free(data, M_DEVBUF);
	if (error != 0)
		return (error);
	SOF_INFO(sc, "IPC4 MODULES_INFO: %u firmware modules (%zu bytes)\n",
	    *count, size);
	for (unsigned i = 0; i < *count; i++)
		SOF_DBG(sc, "IPC4 fw module id=%u %s instances=%u type=0x%08x\n",
		    modules[i].module_id, modules[i].name,
		    modules[i].instance_max, modules[i].type);
	return (0);
}

static void
sof_ipc4_log_topology(struct sof_softc *sc, const struct sof_ipc4_tplg *tplg)
{
	static const char *const kinds[] = { "COPIER/host", "COPIER/DAI",
	    "COPIER/module", "GAIN", "MIXIN", "MIXOUT", "PROCESS" };
	const struct sof_ipc4_pipeline *p;
	const struct sof_ipc4_module *m, *dst;
	const struct sof_ipc4_binding *b;
	char path[384];
	unsigned i, j, k, node, steps;
	size_t used;

	for (i = 0; i < tplg->pipeline_count; i++) {
		p = &tplg->pipelines[i];
		SOF_INFO(sc, "IPC4 pipeline %u %s priority=%u core=%u period_us=%u "
		    "lp=%u mem_pages=%u(est)\n", p->id, p->name, p->priority,
		    p->core_id, p->period_us, p->lp_mode, p->mem_pages);
	}
	for (i = 0; i < tplg->module_count; i++) {
		m = &tplg->modules[i];
		SOF_INFO(sc, "IPC4 module %u:%u ppl=%u %s %s fw=%s core=%u "
		    "pbs=%u cpc=%u ibs=%u obs=%u is_pages=%u fmts=%u/%u "
		    "node=0x%x%s%s\n", m->module_id, m->instance_id,
		    m->pipeline_id, kinds[m->kind], m->name, m->fw_name,
		    m->core_id, m->param_bytes / 4, m->cpc, m->in.buffer_size,
		    m->out.buffer_size, m->is_pages, m->in_formats,
		    m->out_formats, m->kind <= SOF_IPC4_COPIER_MODULE ?
		    sof_ipc4_read_le32(m->param +
		    SOF_IPC4_COPIER_NODE_ID_OFFSET) : 0,
		    m->dai_type[0] != '\0' ? " dai=" : "", m->dai_type);
	}
	for (i = 0; i < tplg->binding_count; i++) {
		b = &tplg->bindings[i];
		m = &tplg->modules[b->src];
		dst = &tplg->modules[b->dst];
		SOF_INFO(sc, "IPC4 bind %u:%u.%u -> %u:%u.%u (%s -> %s)\n",
		    m->module_id, m->instance_id, b->src_queue, dst->module_id,
		    dst->instance_id, b->dst_queue, m->name, dst->name);
	}
	/* Print the downstream path from every module that has no input. */
	for (i = 0; i < tplg->module_count; i++) {
		for (j = 0; j < tplg->binding_count; j++)
			if (tplg->bindings[j].dst == i)
				break;
		if (j != tplg->binding_count)
			continue;
		used = 0;
		node = i;
		for (steps = 0; steps < tplg->module_count; steps++) {
			used += snprintf(path + used, sizeof(path) - used, "%s%s",
			    steps == 0 ? "" : " -> ", tplg->modules[node].name);
			if (used >= sizeof(path))
				break;
			for (k = 0; k < tplg->binding_count; k++)
				if (tplg->bindings[k].src == node)
					break;
			if (k == tplg->binding_count)
				break;
			node = tplg->bindings[k].dst;
		}
		SOF_INFO(sc, "IPC4 path %s\n", path);
	}
	SOF_INFO(sc, "IPC4 topology: %u pipelines, %u modules, %u bindings, "
	    "%u skipped routes\n", tplg->pipeline_count, tplg->module_count,
	    tplg->binding_count, tplg->skipped_routes);
}

static int
sof_ipc4_set_pipeline_state(struct sof_softc *sc,
    struct sof_ipc4_pipeline *p, uint32_t state);
static int
sof_ipc4_delete_pipeline(struct sof_softc *sc,
    struct sof_ipc4_pipeline *p);
static int
sof_ipc4_delete_module(struct sof_softc *sc,
    struct sof_ipc4_module *m);
static int
sof_ipc4_bind_module(struct sof_softc *sc, const struct sof_ipc4_tplg *tplg,
	struct sof_ipc4_binding *b, uint32_t type);
static int
sof_ipc4_instantiate_playback(struct sof_softc *sc,
	struct sof_ipc4_tplg *tplg);
static int
sof_ipc4_instantiate_capture(struct sof_softc *sc,
	struct sof_ipc4_tplg *tplg);

static int
sof_ipc4_load_topology(struct sof_softc *sc)
{
	struct sof_ipc4_fw_module *modules;
	struct sof_ipc4_tplg *tplg;
	const char *reason;
	unsigned count;
	int error;

	modules = malloc(SOF_IPC4_MAX_FW_MODULES * sizeof(*modules), M_DEVBUF,
	    M_WAITOK | M_ZERO);
	error = sof_ipc4_query_modules(sc, modules, &count);
	if (error == 0) {
		tplg = malloc(sizeof(*tplg), M_DEVBUF, M_WAITOK | M_ZERO);
		error = sof_ipc4_tplg_parse(sc->tplg_blob.data,
		    sc->tplg_blob.size, modules, count, tplg, &reason);
		if (error == 0) {
			sc->ipc4_tplg = tplg;
			sof_ipc4_log_topology(sc, tplg);
			error = sof_ipc4_instantiate_playback(sc, tplg);
			if (error == 0) {
				int capture_error = sof_ipc4_instantiate_capture(sc, tplg);
				if (capture_error != 0)
					SOF_INFO(sc, "IPC4 capture unavailable: %d; playback remains active\n",
					    capture_error);
			}
		} else {
			device_printf(sc->dev, "IPC4 topology rejected: %s (%d)\n",
			    reason, error);
			free(tplg, M_DEVBUF);
		}
	}
	free(modules, M_DEVBUF);
	return (error);
}

static int
sof_ipc4_tplg_init(struct sof_softc *sc)
{
	int error;

	error = sof_ipc4_query_config(sc, IPC4_FW_CONFIG);
	if (error == 0)
		error = sof_ipc4_query_config(sc, IPC4_HW_CONFIG_GET);
	if (error == 0)
		error = sof_ipc4_load_topology(sc);
	if (error == 0)
		SOF_INFO(sc, "IPC4 doorbell interrupts=%u\n",
		    atomic_load_acq_int(&sc->ipc4_irq_count));
	return (error);
}

static void
sof_ipc4_tplg_fini(struct sof_softc *sc)
{
	struct sof_ipc4_tplg *tplg = sc->ipc4_tplg;
	unsigned i;

	sc->play_pipe_ready = false;
	if (tplg == NULL)
		return;
	for (i = 0; i < tplg->pipeline_count; i++) {
		struct sof_ipc4_pipeline *p = &tplg->pipelines[i];
		if (p->created &&
		    (p->id == 1 || p->id == 2 || p->id == 3 || p->id == 4 ||
		    p->id == 11 || p->id == 12) &&
		    p->state == SOF_IPC4_PIPELINE_STATE_RUNNING)
			(void)sof_ipc4_set_pipeline_state(sc, p,
			    SOF_IPC4_PIPELINE_STATE_PAUSED);
	}
	sof_dsp_ipc4_capture_stop(sc);
	for (i = 0; i < tplg->pipeline_count; i++) {
		struct sof_ipc4_pipeline *p = &tplg->pipelines[i];
		if (p->created &&
		    (p->id == 1 || p->id == 2 || p->id == 3 || p->id == 4 ||
		    p->id == 11 || p->id == 12))
			(void)sof_ipc4_set_pipeline_state(sc, p,
			    SOF_IPC4_PIPELINE_STATE_RESET);
	}
	for (i = tplg->binding_count; i > 0; i--) {
		struct sof_ipc4_binding *b = &tplg->bindings[i - 1];
		if (b->bound && tplg->modules[b->src].initialized &&
		    tplg->modules[b->dst].initialized)
			(void)sof_ipc4_bind_module(sc, tplg, b,
			    SOF_IPC4_MOD_UNBIND);
	}
	for (i = 0; i < tplg->module_count; i++) {
		struct sof_ipc4_module *m = &tplg->modules[i];
		if ((m->pipeline_id == 1 || m->pipeline_id == 2 ||
		    m->pipeline_id == 3 || m->pipeline_id == 4 ||
		    m->pipeline_id == 11 || m->pipeline_id == 12) &&
		    m->initialized)
			(void)sof_ipc4_delete_module(sc, m);
	}
	for (i = 0; i < tplg->pipeline_count; i++) {
		struct sof_ipc4_pipeline *p = &tplg->pipelines[i];
		if ((p->id == 1 || p->id == 2 || p->id == 3 || p->id == 4 ||
		    p->id == 11 || p->id == 12) && p->created)
			(void)sof_ipc4_delete_pipeline(sc, p);
	}
	sc->dmic_pipe_ready = false;
	sc->dmic_streaming = false;
	sc->hda_cap_ready = false;
	free(tplg, M_DEVBUF);
	sc->ipc4_tplg = NULL;
}

static int
sof_ipc4_set_capture_gain(struct sof_softc *sc, unsigned left, unsigned right)
{
	struct ipc4_peak_volume_config config;
	struct ipc4_module_large_config message;
	struct sof_ipc4_module *gain;
	struct sof_ipc4_tplg *tplg = sc->ipc4_tplg;
	uint32_t primary, extension, values[2];
	size_t rx;
	unsigned i;
	int error;

	if (tplg == NULL)
		return (ENXIO);
	for (i = 0; i < tplg->module_count; i++)
		if (strcmp(tplg->modules[i].name, "gain.12.1") == 0)
			break;
	if (i == tplg->module_count || !tplg->modules[i].initialized)
		return (ENXIO);
	gain = &tplg->modules[i];
	values[0] = sof_ipc4_capture_gain(left);
	values[1] = sof_ipc4_capture_gain(right);
	for (i = 0; i < 2; i++) {
		memset(&config, 0, sizeof(config));
		config.channel_id = htole32(i);
		config.target_volume = htole32(values[i]);
		memset(&message, 0, sizeof(message));
		message.primary.r.module_id = gain->module_id;
		message.primary.r.instance_id = gain->instance_id;
		message.primary.r.type = SOF_IPC4_MOD_LARGE_CONFIG_SET;
		message.primary.r.msg_tgt = SOF_IPC4_MESSAGE_TARGET_MODULE_MSG;
		message.extension.r.large_param_id = IPC4_VOLUME;
		message.extension.r.init_block = 1;
		message.extension.r.final_block = 1;
		message.extension.r.data_off_size = sizeof(config);
		primary = message.primary.dat;
		extension = message.extension.dat;
		error = sof_ipc4_tx(sc, primary, extension, &config,
		    sizeof(config), NULL, 0, &rx);
		if (error != 0)
			return (error);
	}
	return (0);
}

static int
sof_ipc4_create_pipeline(struct sof_softc *sc, struct sof_ipc4_pipeline *p)
{
	struct ipc4_pipeline_create request;
	size_t rx;
	int error;

	memset(&request, 0, sizeof(request));
	request.primary.r.ppl_mem_size = p->mem_pages & 0x7ffU;
	request.primary.r.ppl_priority = p->priority;
	request.primary.r.instance_id = p->id;
	request.primary.r.type = SOF_IPC4_GLB_CREATE_PIPELINE;
	request.extension.r.lp = p->lp_mode;
	request.extension.r.core_id = p->core_id;
	error = sof_ipc4_tx(sc, request.primary.dat, request.extension.dat,
	    NULL, 0, NULL, 0, &rx);
	if (error == 0)
		p->created = 1;
	SOF_INFO(sc, "IPC4 CREATE_PIPELINE id=%u %s status=0x%08x error=%d\n",
	    p->id, p->name, sc->ipc4_reply_status, error);
	return (error);
}

static int
sof_ipc4_set_pipeline_state(struct sof_softc *sc,
    struct sof_ipc4_pipeline *p, uint32_t state)
{
	struct ipc4_pipeline_set_state request;
	size_t rx;
	int error;

	memset(&request, 0, sizeof(request));
	request.primary.r.ppl_state = state;
	request.primary.r.ppl_id = p->id;
	request.primary.r.type = SOF_IPC4_GLB_SET_PIPELINE_STATE;
	error = sof_ipc4_tx(sc, request.primary.dat, request.extension.dat,
	    NULL, 0, NULL, 0, &rx);
	if (error == 0)
		p->state = (uint8_t)state;
	SOF_INFO(sc, "IPC4 SET_PIPELINE_STATE id=%u state=%u status=0x%08x error=%d\n",
	    p->id, state, sc->ipc4_reply_status, error);
	return (error);
}

static int
sof_ipc4_delete_pipeline(struct sof_softc *sc, struct sof_ipc4_pipeline *p)
{
	struct ipc4_pipeline_delete request;
	size_t rx;
	int error;

	memset(&request, 0, sizeof(request));
	request.primary.r.instance_id = p->id;
	request.primary.r.type = SOF_IPC4_GLB_DELETE_PIPELINE;
	error = sof_ipc4_tx(sc, request.primary.dat, request.extension.dat,
	    NULL, 0, NULL, 0, &rx);
	if (error == 0)
		p->created = 0;
	SOF_INFO(sc, "IPC4 DELETE_PIPELINE id=%u status=0x%08x error=%d\n",
	    p->id, sc->ipc4_reply_status, error);
	return (error);
}

static int
sof_ipc4_init_module(struct sof_softc *sc, struct sof_ipc4_module *m)
{
	struct ipc4_module_init_instance request;
	struct sof_ipc4_request config_request;
	const struct sof_ipc4_module_config *config;
	const void *payload = m->init_extra_bytes != 0 ? m->init_extra : m->param;
	size_t payload_bytes = m->init_extra_bytes != 0 ?
	    m->init_extra_bytes : m->param_bytes;
	uint32_t dwords = (uint32_t)(payload_bytes / 4U);
	size_t rx;
	unsigned i;
	int error;

	if (payload_bytes == 0 || (payload_bytes & 3U) != 0 || dwords > 0xffffU)
		return (EMSGSIZE);
	memset(&request, 0, sizeof(request));
	request.primary.r.module_id = m->module_id;
	request.primary.r.instance_id = m->instance_id;
	request.primary.r.type = SOF_IPC4_MOD_INIT_INSTANCE;
	request.primary.r.msg_tgt = SOF_IPC4_MESSAGE_TARGET_MODULE_MSG;
	request.extension.r.param_block_size = dwords;
	request.extension.r.ppl_instance_id = m->pipeline_id;
	request.extension.r.core_id = m->core_id;
	error = sof_ipc4_tx(sc, request.primary.dat, request.extension.dat,
	    payload, payload_bytes, NULL, 0, &rx);
	if (error == 0)
		m->initialized = 1;
	SOF_INFO(sc, "IPC4 INIT_INSTANCE module=%u:%u %s ppl=%u pbs=%u status=0x%08x error=%d\n",
	    m->module_id, m->instance_id, m->name, m->pipeline_id, dwords,
	    sc->ipc4_reply_status, error);
	if (error != 0 || m->kind != SOF_IPC4_PROCESS)
		return (error);
	for (i = 0; i < m->config_count; i++) {
		config = &m->configs[i];
		error = sof_ipc4_module_config_request(m, config, &config_request);
		if (error == 0)
			error = sof_ipc4_tx(sc, config_request.primary,
			    config_request.extension, config->data, config->size,
			    NULL, 0, &rx);
		SOF_INFO(sc, "IPC4 LARGE_CONFIG_SET %s ppl=%u param_id=%u size=%u status=0x%08x error=%d\n",
		    m->name, m->pipeline_id, config->param_id, config->size,
		    sc->ipc4_reply_status, error);
		if (error != 0)
			return (error);
	}
	return (error);
}

static int
sof_ipc4_delete_module(struct sof_softc *sc, struct sof_ipc4_module *m)
{
	struct ipc4_module_delete_instance request;
	size_t rx;
	int error;

	memset(&request, 0, sizeof(request));
	request.primary.r.module_id = m->module_id;
	request.primary.r.instance_id = m->instance_id;
	request.primary.r.type = SOF_IPC4_MOD_DELETE_INSTANCE;
	request.primary.r.msg_tgt = SOF_IPC4_MESSAGE_TARGET_MODULE_MSG;
	error = sof_ipc4_tx(sc, request.primary.dat, request.extension.dat,
	    NULL, 0, NULL, 0, &rx);
	if (error == 0)
		m->initialized = 0;
	SOF_INFO(sc, "IPC4 DELETE_INSTANCE module=%u:%u status=0x%08x error=%d\n",
	    m->module_id, m->instance_id, sc->ipc4_reply_status, error);
	return (error);
}

static int
sof_ipc4_bind_module(struct sof_softc *sc, const struct sof_ipc4_tplg *tplg,
	struct sof_ipc4_binding *b, uint32_t type)
{
	const struct sof_ipc4_module *src = &tplg->modules[b->src];
	const struct sof_ipc4_module *dst = &tplg->modules[b->dst];
	struct ipc4_module_bind_unbind request;
	size_t rx;
	int error;

	memset(&request, 0, sizeof(request));
	request.primary.r.module_id = src->module_id;
	request.primary.r.instance_id = src->instance_id;
	request.primary.r.type = type;
	request.primary.r.msg_tgt = SOF_IPC4_MESSAGE_TARGET_MODULE_MSG;
	request.extension.r.dst_module_id = dst->module_id;
	request.extension.r.dst_instance_id = dst->instance_id;
	request.extension.r.dst_queue = b->dst_queue;
	request.extension.r.src_queue = b->src_queue;
	error = sof_ipc4_tx(sc, request.primary.dat, request.extension.dat,
	    NULL, 0, NULL, 0, &rx);
	if (error == 0)
		b->bound = (type == SOF_IPC4_MOD_BIND);
	SOF_INFO(sc, "IPC4 %s %u:%u.%u -> %u:%u.%u status=0x%08x error=%d\n",
	    type == SOF_IPC4_MOD_BIND ? "BIND" : "UNBIND",
	    src->module_id, src->instance_id, b->src_queue,
	    dst->module_id, dst->instance_id, b->dst_queue,
	    sc->ipc4_reply_status, error);
	return (error);
}

static int
sof_ipc4_bind_selected(struct sof_softc *sc, struct sof_ipc4_tplg *tplg,
    const uint8_t *selected)
{
	uint8_t order[SOF_IPC4_MAX_BINDINGS];
	unsigned count, i;
	int error;

	error = sof_ipc4_order_bindings(tplg, selected, order, &count);
	if (error != 0)
		return (error);
	for (i = 0; i < count; i++) {
		error = sof_ipc4_bind_module(sc, tplg, &tplg->bindings[order[i]],
		    SOF_IPC4_MOD_BIND);
		if (error != 0)
			return (error);
	}
	return (0);
}

static struct sof_ipc4_pipeline *
sof_ipc4_find_pipeline(struct sof_ipc4_tplg *tplg, uint32_t id)
{
	unsigned i;
	for (i = 0; i < tplg->pipeline_count; i++)
		if (tplg->pipelines[i].id == id)
			return (&tplg->pipelines[i]);
	return (NULL);
}

static void
sof_ipc4_rollback_playback(struct sof_softc *sc, struct sof_ipc4_tplg *tplg)
{
	unsigned i;
	for (i = 0; i < tplg->pipeline_count; i++) {
		struct sof_ipc4_pipeline *p = &tplg->pipelines[i];
		if ((p->id == 1 || p->id == 2) && p->created &&
		    p->state == SOF_IPC4_PIPELINE_STATE_RUNNING)
			(void)sof_ipc4_set_pipeline_state(sc, p,
			    SOF_IPC4_PIPELINE_STATE_PAUSED);
	}
	for (i = 0; i < tplg->pipeline_count; i++) {
		struct sof_ipc4_pipeline *p = &tplg->pipelines[i];
		if ((p->id == 1 || p->id == 2) && p->created &&
		    p->state != SOF_IPC4_PIPELINE_STATE_RESET)
			(void)sof_ipc4_set_pipeline_state(sc, p,
			    SOF_IPC4_PIPELINE_STATE_RESET);
	}
	for (i = tplg->binding_count; i > 0; i--) {
		struct sof_ipc4_binding *b = &tplg->bindings[i - 1];
		if (b->bound && (tplg->modules[b->src].pipeline_id == 1 ||
		    tplg->modules[b->src].pipeline_id == 2))
			(void)sof_ipc4_bind_module(sc, tplg, b, SOF_IPC4_MOD_UNBIND);
	}
	for (i = 0; i < tplg->module_count; i++) {
		if ((tplg->modules[i].pipeline_id == 1 ||
		    tplg->modules[i].pipeline_id == 2) &&
		    tplg->modules[i].initialized)
			(void)sof_ipc4_delete_module(sc, &tplg->modules[i]);
	}
	for (i = 0; i < tplg->pipeline_count; i++) {
		struct sof_ipc4_pipeline *p = &tplg->pipelines[i];
		if ((p->id == 1 || p->id == 2) && p->created)
			(void)sof_ipc4_delete_pipeline(sc, p);
	}
}

static int
sof_ipc4_instantiate_playback(struct sof_softc *sc, struct sof_ipc4_tplg *tplg)
{
	struct sof_ipc4_pipeline *p1 = sof_ipc4_find_pipeline(tplg, 1);
	struct sof_ipc4_pipeline *p2 = sof_ipc4_find_pipeline(tplg, 2);
	uint8_t selected[SOF_IPC4_MAX_MODULES] = { 0 };
	unsigned i, gain, dai, host;
	uint32_t host_node, link_node;
	int error;

	if (p1 == NULL || p2 == NULL)
		return (ENOENT);
	gain = dai = host = tplg->module_count;
	for (i = 0; i < tplg->module_count; i++) {
		struct sof_ipc4_module *m = &tplg->modules[i];
		selected[i] = m->pipeline_id == 1 || m->pipeline_id == 2;
		if (strcmp(m->name, "gain.2.1") == 0)
			gain = i;
		else if (strcmp(m->name, "dai-copier.HDA.Analog.playback") == 0)
			dai = i;
		else if (strcmp(m->name, "host-copier.0.playback") == 0)
			host = i;
		if (strcmp(m->name, "host-copier.0.playback") == 0)
			error = sof_ipc4_copier_set_dma_index(m, 0);
		else if (strcmp(m->name, "dai-copier.HDA.Analog.playback") == 0)
			error = sof_ipc4_copier_set_dma_index(m, 1);
		else
			continue;
		if (error != 0)
			return (error);
	}
	if (gain == tplg->module_count || dai == tplg->module_count ||
	    host == tplg->module_count)
		return (ENOENT);
	host_node = sof_ipc4_read_le32(tplg->modules[host].param +
	    SOF_IPC4_COPIER_NODE_ID_OFFSET);
	link_node = sof_ipc4_read_le32(tplg->modules[dai].param +
	    SOF_IPC4_COPIER_NODE_ID_OFFSET);
	SOF_INFO(sc, "IPC4 playback node_id host=0x%08x hda0out=0x%08x\n",
	    host_node, link_node);

	if ((error = sof_ipc4_create_pipeline(sc, p1)) != 0)
		goto fail;
	if ((error = sof_ipc4_create_pipeline(sc, p2)) != 0)
		goto fail;
	for (i = 0; i < tplg->module_count; i++) {
		struct sof_ipc4_module *m = &tplg->modules[i];
		if ((m->pipeline_id == 1 || m->pipeline_id == 2) &&
		    (error = sof_ipc4_init_module(sc, m)) != 0)
			goto fail;
	}
	if ((error = sof_ipc4_bind_selected(sc, tplg, selected)) != 0)
		goto fail;

	if ((error = sof_ipc4_set_pipeline_state(sc, p1,
	    SOF_IPC4_PIPELINE_STATE_PAUSED)) != 0)
		goto fail;
	if ((error = sof_ipc4_set_pipeline_state(sc, p2,
	    SOF_IPC4_PIPELINE_STATE_PAUSED)) != 0)
		goto fail;
	if ((error = sof_start_ipc4_playback_host(sc)) != 0)
		goto fail;
	if ((error = sof_prepare_ipc4_playback_link(sc)) != 0)
		goto fail;
	if ((error = sof_ipc4_set_pipeline_state(sc, p2,
	    SOF_IPC4_PIPELINE_STATE_RUNNING)) != 0) {
		if (error == ETIMEDOUT) {
			SOF_INFO(sc, "IPC4 pipeline 2 RUNNING timeout: DSP trace window\n");
			sof_dsp_dump_trace_window(sc);
		}
		goto fail;
	}
	if ((error = sof_start_ipc4_playback_link(sc)) != 0)
		goto fail;
	if ((error = sof_ipc4_set_pipeline_state(sc, p1,
	    SOF_IPC4_PIPELINE_STATE_RUNNING)) != 0)
		goto fail;
	sc->play_pipe_ready = true;
	SOF_INFO(sc, "IPC4 playback graph started: pipelines 1+2, HDA0.OUT\n");
	return (0);
fail:
	sof_ipc4_rollback_playback(sc, tplg);
	return (error);
}

static bool
sof_ipc4_capture_pipeline_id(uint8_t id)
{
	return (id == 3 || id == 4 || id == 11 || id == 12);
}

static void
sof_ipc4_rollback_capture(struct sof_softc *sc, struct sof_ipc4_tplg *tplg)
{
	unsigned i;

	for (i = 0; i < tplg->pipeline_count; i++) {
		struct sof_ipc4_pipeline *p = &tplg->pipelines[i];
		if (sof_ipc4_capture_pipeline_id(p->id) && p->created &&
		    p->state == SOF_IPC4_PIPELINE_STATE_RUNNING)
			(void)sof_ipc4_set_pipeline_state(sc, p,
			    SOF_IPC4_PIPELINE_STATE_PAUSED);
	}
	sof_dsp_ipc4_capture_stop(sc);
	for (i = 0; i < tplg->pipeline_count; i++) {
		struct sof_ipc4_pipeline *p = &tplg->pipelines[i];
		if (sof_ipc4_capture_pipeline_id(p->id) && p->created)
			(void)sof_ipc4_set_pipeline_state(sc, p,
			    SOF_IPC4_PIPELINE_STATE_RESET);
	}
	for (i = tplg->binding_count; i > 0; i--) {
		struct sof_ipc4_binding *b = &tplg->bindings[i - 1];
		if (b->bound &&
		    (sof_ipc4_capture_pipeline_id(
		    tplg->modules[b->src].pipeline_id) ||
		    sof_ipc4_capture_pipeline_id(
		    tplg->modules[b->dst].pipeline_id)))
			(void)sof_ipc4_bind_module(sc, tplg, b,
			    SOF_IPC4_MOD_UNBIND);
	}
	for (i = 0; i < tplg->module_count; i++) {
		struct sof_ipc4_module *m = &tplg->modules[i];
		if (sof_ipc4_capture_pipeline_id(m->pipeline_id) && m->initialized)
			(void)sof_ipc4_delete_module(sc, m);
	}
	for (i = 0; i < tplg->pipeline_count; i++) {
		struct sof_ipc4_pipeline *p = &tplg->pipelines[i];
		if (sof_ipc4_capture_pipeline_id(p->id) && p->created)
			(void)sof_ipc4_delete_pipeline(sc, p);
	}
	sc->dmic_pipe_ready = false;
	sc->dmic_streaming = false;
	sc->hda_cap_ready = false;
}

static int
sof_ipc4_instantiate_capture(struct sof_softc *sc, struct sof_ipc4_tplg *tplg)
{
	struct sof_ipc4_pipeline *p3 = sof_ipc4_find_pipeline(tplg, 3);
	struct sof_ipc4_pipeline *p4 = sof_ipc4_find_pipeline(tplg, 4);
	struct sof_ipc4_pipeline *p11 = sof_ipc4_find_pipeline(tplg, 11);
	struct sof_ipc4_pipeline *p12 = sof_ipc4_find_pipeline(tplg, 12);
	struct sof_ipc4_module *dmic_dai, *dmic_gain, *dmic_host;
	struct sof_ipc4_module *hda_dai, *hda_host;
	struct sof_ipc4_pipeline *pipelines[4];
	uint8_t selected[SOF_IPC4_MAX_MODULES] = { 0 };
	uint32_t dmic_first, dmic_second, hda_first, hda_second;
	uint64_t llp_first, llp_second;
	unsigned modules[5], i;
	int error;

	if (p3 == NULL || p4 == NULL || p11 == NULL || p12 == NULL ||
	    sc->nhlt_dmic_config_size == 0)
		return (ENOENT);
	modules[0] = sof_ipc4_find_module(tplg,
	    "dai-copier.DMIC.dmic01.capture");
	modules[1] = sof_ipc4_find_module(tplg, "gain.12.1");
	modules[2] = sof_ipc4_find_module(tplg, "host-copier.6.capture");
	modules[3] = sof_ipc4_find_module(tplg,
	    "dai-copier.HDA.Analog.capture");
	modules[4] = sof_ipc4_find_module(tplg, "host-copier.0.capture");
	for (i = 0; i < nitems(modules); i++)
		if (modules[i] == tplg->module_count)
			return (ENOENT);
	dmic_dai = &tplg->modules[modules[0]];
	dmic_gain = &tplg->modules[modules[1]];
	dmic_host = &tplg->modules[modules[2]];
	hda_dai = &tplg->modules[modules[3]];
	hda_host = &tplg->modules[modules[4]];
	if (dmic_dai->kind != SOF_IPC4_COPIER_DAI ||
	    dmic_gain->kind != SOF_IPC4_GAIN ||
	    dmic_host->kind != SOF_IPC4_COPIER_HOST ||
	    hda_dai->kind != SOF_IPC4_COPIER_DAI ||
	    hda_host->kind != SOF_IPC4_COPIER_HOST)
		return (EINVAL);
	if ((error = sof_ipc4_copier_set_gateway_node(dmic_dai, 0,
	    ipc4_dmic_link_input_class)) != 0 ||
	    (error = sof_ipc4_copier_set_gateway_node(dmic_host, 0,
	    ipc4_hda_host_input_class)) != 0 ||
	    (error = sof_ipc4_copier_set_gateway_node(hda_dai, 2,
	    ipc4_hda_link_input_class)) != 0 ||
	    (error = sof_ipc4_copier_set_gateway_node(hda_host, 1,
	    ipc4_hda_host_input_class)) != 0 ||
	    (error = sof_ipc4_copier_set_gateway_config(dmic_dai,
	    sc->nhlt_dmic_config, sc->nhlt_dmic_config_size)) != 0)
		return (error);
	pipelines[0] = p12;
	pipelines[1] = p11;
	pipelines[2] = p4;
	pipelines[3] = p3;
	for (i = 0; i < nitems(pipelines); i++) {
		if ((error = sof_ipc4_create_pipeline(sc, pipelines[i])) != 0)
			goto fail;
	}
	for (i = 0; i < tplg->module_count; i++) {
		selected[i] = sof_ipc4_capture_pipeline_id(tplg->modules[i].pipeline_id);
		if (selected[i] &&
		    (error = sof_ipc4_init_module(sc, &tplg->modules[i])) != 0)
			goto fail;
	}
	if ((error = sof_ipc4_bind_selected(sc, tplg, selected)) != 0)
		goto fail;
	for (i = 0; i < nitems(pipelines); i++) {
		if ((error = sof_ipc4_set_pipeline_state(sc, pipelines[i],
		    SOF_IPC4_PIPELINE_STATE_PAUSED)) != 0)
			goto fail;
	}
	if ((error = sof_dsp_ipc4_capture_prepare(sc)) != 0 ||
	    (error = sof_dsp_ipc4_capture_start_hosts(sc)) != 0)
		goto fail;
	if ((error = sof_ipc4_set_pipeline_state(sc, p12,
	    SOF_IPC4_PIPELINE_STATE_RUNNING)) != 0 ||
	    (error = sof_ipc4_set_pipeline_state(sc, p11,
	    SOF_IPC4_PIPELINE_STATE_RUNNING)) != 0 ||
	    (error = sof_ipc4_set_pipeline_state(sc, p4,
	    SOF_IPC4_PIPELINE_STATE_RUNNING)) != 0 ||
	    (error = sof_ipc4_set_pipeline_state(sc, p3,
	    SOF_IPC4_PIPELINE_STATE_RUNNING)) != 0)
		goto fail;
	if ((error = sof_start_ipc4_hda_capture(sc)) != 0)
		goto fail;
	sc->dmic_channels = sc->nhlt_dmic_channels;
	sc->dmic_fifo_fs = SOF_DEFAULT_SAMPLE_RATE;
	sc->dmic_fifo_bits = SOF_DEFAULT_SAMPLE_BITS;
	sc->dmic_pipe_ready = true;
	sc->dmic_streaming = true;
	sc->hda_cap_ready = true;
	if ((error = sof_ipc4_set_capture_gain(sc, sc->saved_mic_left,
	    sc->saved_mic_right)) != 0)
		goto fail;
	dmic_first = sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_LPIB);
	hda_first = sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_LPIB);
	llp_first = ((uint64_t)sof_hda_read4(sc,
	    sc->ipc4_capture_link_off + 12) << 32) |
	    sof_hda_read4(sc, sc->ipc4_capture_link_off + 8);
	DELAY(100000);
	dmic_second = sof_hda_read4(sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_LPIB);
	hda_second = sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_LPIB);
	llp_second = ((uint64_t)sof_hda_read4(sc,
	    sc->ipc4_capture_link_off + 12) << 32) |
	    sof_hda_read4(sc, sc->ipc4_capture_link_off + 8);
	SOF_INFO(sc, "IPC4 capture progress SD0 LPIB=%u->%u SD1 LPIB=%u->%u "
	    "SD1_CTL=0x%08x STS=0x%02x PPLC=0x%zx CTL=0x%08x "
	    "LLP=%ju->%ju\n", dmic_first, dmic_second, hda_first, hda_second,
	    sof_hda_read4(sc, SOF_HDA_SD1_BASE + SOF_HDA_SD_CTL),
	    bus_read_1(sc->hda_res, SOF_HDA_SD1_BASE + SOF_HDA_SD_STS),
	    sc->ipc4_capture_link_off,
	    sof_hda_read4(sc, sc->ipc4_capture_link_off),
	    (uintmax_t)llp_first, (uintmax_t)llp_second);
	SOF_INFO(sc, "IPC4 capture started: DMIC pipelines 12+11, HDA pipelines 4+3\n");
	return (0);
fail:
	device_printf(sc->dev, "IPC4 capture initialization failed: %d\n", error);
	sof_ipc4_rollback_capture(sc, tplg);
	return (error);
}

const struct sof_ipc_ops sof_ipc4_ops = {
	.tplg_init = sof_ipc4_tplg_init,
	.tplg_fini = sof_ipc4_tplg_fini,
	.set_capture_gain = sof_ipc4_set_capture_gain,
	.quirks = NULL,
};
#endif