#ifndef _SND_SOF_IPC4_H_
#define _SND_SOF_IPC4_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/types.h>
#else
#include <stddef.h>
#include <stdint.h>
#endif

#include <ipc4/base_fw.h>
#include <ipc4/error_status.h>
#include <ipc4/gateway.h>
#include <ipc4/header.h>
#include <ipc4/module.h>
#include <ipc4/notification.h>
#include <ipc4/peak_volume.h>
#include <ipc4/pipeline.h>
#include <module/ipc4/base-config.h>

/* Tiger Lake BAR4 IPC register offsets; these are platform MMIO, not ABI opcodes. */
#define SOF_IPC4_HIPCTDR		0xc0U
#define SOF_IPC4_HIPCTDA		0xc4U
#define SOF_IPC4_HIPCTDD		0xc8U
#define SOF_IPC4_HIPCIDR		0xd0U
#define SOF_IPC4_HIPCIDA		0xd4U
#define SOF_IPC4_HIPCIDD		0xd8U
#define SOF_IPC4_HIPCCTL		0xe8U
#define SOF_IPC4_ADSPIC		0x08U
#define SOF_IPC4_IRQ_BITS		3U

static inline uint32_t
sof_ipc4_capture_gain(unsigned percent)
{
	static const uint32_t gains[] = {
		16462U << 15, 18471U << 15, 20724U << 15,
		23253U << 15, 26090U << 15, 29274U << 15,
		32846U << 15, 36854U << 15, 41350U << 15,
		0x5a82799aU, 52057U << 15, 58409U << 15, 0x7fffffffU
	};
	unsigned scaled, index, fraction;

	if (percent == 0)
		return (0);
	if (percent >= 100)
		return (0x7fffffffU);
	scaled = percent * 12;
	index = scaled / 100;
	fraction = scaled % 100;
	return (gains[index] + (uint32_t)(((uint64_t)(gains[index + 1] -
	    gains[index]) * fraction + 50) / 100));
}

/* Size of struct sof_man_module; the reply is limited to one 4 KiB block. */
#define SOF_IPC4_MODULE_ENTRY_SIZE	116U
#define SOF_IPC4_MAX_FW_MODULES		35U
#define SOF_IPC4_MAX_MODULES		48U
#define SOF_IPC4_MAX_BINDINGS		48U
#define SOF_IPC4_MAX_CONFIGS		16U
#define SOF_IPC4_MAILBOX_SIZE		4096U
#define SOF_IPC4_NAME_SIZE		44U
#define SOF_IPC4_BASE_CFG_SIZE		sizeof(struct ipc4_base_module_cfg)
#define SOF_IPC4_COPIER_NODE_ID_OFFSET	(sizeof(struct ipc4_base_module_cfg) + \
	    sizeof(struct ipc4_audio_format) + sizeof(uint32_t))
#define SOF_IPC4_COPIER_CFG_SIZE	(SOF_IPC4_COPIER_NODE_ID_OFFSET + \
	    4U * sizeof(uint32_t))
enum sof_ipc4_message_kind {
	SOF_IPC4_MESSAGE_OTHER,
	SOF_IPC4_MESSAGE_FW_READY,
	SOF_IPC4_MESSAGE_REPLY
};

struct sof_ipc4_fw_module {
	uint8_t uuid[16];
	char name[9];
	uint16_t module_id;
	uint16_t instance_max;
	uint32_t type;
};

enum sof_ipc4_module_kind {
	SOF_IPC4_COPIER_HOST,
	SOF_IPC4_COPIER_DAI,
	SOF_IPC4_COPIER_MODULE,
	SOF_IPC4_GAIN,
	SOF_IPC4_MIXIN,
	SOF_IPC4_MIXOUT,
	SOF_IPC4_PROCESS
};

struct sof_ipc4_format {
	uint32_t pin_index;
	uint32_t rate;
	uint32_t depth;
	uint32_t ch_map;
	uint32_t ch_cfg;
	uint32_t interleaving;
	uint32_t fmt_cfg;	/* channels | valid_bits << 8 | type << 16 */
	uint32_t buffer_size;	/* IBS or OBS */
};

struct sof_ipc4_pipeline {
	char name[SOF_IPC4_NAME_SIZE];
	uint8_t id;
	uint8_t priority;
	uint8_t core_id;
	uint8_t lp_mode;
	uint32_t period_us;
	uint32_t mem_pages;
	uint8_t created;
	uint8_t state;
};

struct sof_ipc4_module_config {
	const uint8_t *data;
	uint32_t size;
	uint32_t param_id;
};

struct sof_ipc4_module {
	char name[SOF_IPC4_NAME_SIZE];
	char dai_type[8];
	uint8_t uuid[16];
	char fw_name[9];
	uint16_t module_id;
	uint8_t instance_id;
	uint8_t pipeline_id;
	uint8_t kind;
	uint8_t core_id;
	uint32_t fw_type;
	uint32_t cpc, is_pages;
	uint32_t in_pins, out_pins;
	uint32_t in_formats, out_formats;
	uint32_t node_type, dai_index, direction, deep_buffer_ms;
	uint32_t gain_init, curve_type, curve_duration;
	unsigned config_count;
	struct sof_ipc4_module_config configs[SOF_IPC4_MAX_CONFIGS];
	/* First listed format of each direction; Stage 3B selects by stream. */
	struct sof_ipc4_format in, out;
	uint16_t param_bytes;
	uint8_t param[SOF_IPC4_COPIER_CFG_SIZE];
	uint16_t init_extra_bytes;
	uint8_t init_extra[4096];
	uint8_t initialized;
	uint8_t bound;
};

struct sof_ipc4_binding {
	uint8_t src, dst;	/* indexes into modules[] */
	uint8_t src_queue, dst_queue;
	uint8_t bound;
};

struct sof_ipc4_tplg {
	unsigned pipeline_count, module_count, binding_count, skipped_routes;
	struct sof_ipc4_pipeline pipelines[IPC4_MAX_PPL_COUNT];
	struct sof_ipc4_module modules[SOF_IPC4_MAX_MODULES];
	struct sof_ipc4_binding bindings[SOF_IPC4_MAX_BINDINGS];
};

struct sof_ipc4_tlv {
	uint32_t type;
	uint32_t length;
	const uint8_t *data;
};

struct sof_ipc4_request {
	uint32_t primary;
	uint32_t extension;
};

int sof_ipc4_base_config_request(uint32_t parameter,
    struct sof_ipc4_request *request);
int sof_ipc4_module_config_request(const struct sof_ipc4_module *module,
	const struct sof_ipc4_module_config *config,
	struct sof_ipc4_request *request);
int sof_ipc4_tdfb_prepare(struct sof_ipc4_module *module);
int sof_ipc4_order_bindings(const struct sof_ipc4_tplg *tplg,
	const uint8_t *selected, uint8_t *order, unsigned *count);
int sof_ipc4_parse_modules(const uint8_t *data, size_t size,
    struct sof_ipc4_fw_module *modules, unsigned max, unsigned *count);
int sof_ipc4_tplg_parse(const void *data, size_t size,
    const struct sof_ipc4_fw_module *fw, unsigned fw_count,
    struct sof_ipc4_tplg *tplg, const char **reason);
int sof_ipc4_copier_set_dma_index(struct sof_ipc4_module *module,
    unsigned index);
int sof_ipc4_copier_set_gateway_node(struct sof_ipc4_module *module,
	unsigned index, unsigned dma_type);
int sof_ipc4_copier_set_gateway_config(struct sof_ipc4_module *module,
	const void *config, size_t size);

#ifdef _KERNEL
struct sof_softc;
struct sof_ipc_ops;
extern const struct sof_ipc_ops sof_ipc4_ops;
void sof_ipc4_intr(struct sof_softc *sc, bool from_irq);
int sof_ipc4_wait_ready(struct sof_softc *sc);
int sof_ipc4_tx(struct sof_softc *sc, uint32_t primary, uint32_t extension,
	const void *tx_data, size_t tx_bytes, void *rx_data, size_t rx_max,
	size_t *rx_bytes);
#endif

static inline uint32_t
sof_ipc4_read_le32(const uint8_t *data)
{
	return ((uint32_t)data[0] | ((uint32_t)data[1] << 8) |
	    ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24));
}

static inline int
sof_ipc4_tlv_next(const uint8_t *data, size_t size, size_t *offset,
    struct sof_ipc4_tlv *tlv)
{
	size_t remaining;

	if (*offset > size)
		return (-1);
	remaining = size - *offset;
	if (remaining == 0)
		return (0);
	if (data == NULL || remaining < 8)
		return (-1);
	tlv->type = sof_ipc4_read_le32(data + *offset);
	tlv->length = sof_ipc4_read_le32(data + *offset + 4);
	if (tlv->length > remaining - 8)
		return (-1);
	tlv->data = data + *offset + 8;
	*offset += 8 + (size_t)tlv->length;
	return (1);
}

static inline enum sof_ipc4_message_kind
sof_ipc4_classify(uint32_t primary)
{
	struct ipc4_message_reply reply;
	struct ipc4_message_request request;
	union ipc4_notification_header notification;

	reply.primary.dat = primary;
	request.primary.dat = primary;
	if (reply.primary.r.rsp == SOF_IPC4_MESSAGE_DIR_MSG_REPLY)
		return (SOF_IPC4_MESSAGE_REPLY);
	notification.dat = primary;
	if (request.primary.r.msg_tgt == SOF_IPC4_MESSAGE_TARGET_FW_GEN_MSG &&
	    request.primary.r.type == SOF_IPC4_GLB_NOTIFICATION &&
	    notification.r.notif_type == SOF_IPC4_NOTIFY_FW_READY)
		return (SOF_IPC4_MESSAGE_FW_READY);
	return (SOF_IPC4_MESSAGE_OTHER);
}

#endif