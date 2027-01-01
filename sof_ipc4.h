#ifndef _SND_SOF_IPC4_H_
#define _SND_SOF_IPC4_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/types.h>
#else
#include <stddef.h>
#include <stdint.h>
#endif

#define SOF_IPC4_HIPCTDR		0xc0U
#define SOF_IPC4_HIPCTDA		0xc4U
#define SOF_IPC4_HIPCTDD		0xc8U
#define SOF_IPC4_HIPCIDR		0xd0U
#define SOF_IPC4_HIPCIDA		0xd4U
#define SOF_IPC4_HIPCIDD		0xd8U
#define SOF_IPC4_HIPCCTL		0xe8U
#define SOF_IPC4_ADSPIC		0x08U
#define SOF_IPC4_IRQ_BITS		3U

#define SOF_IPC4_TARGET_MODULE		(1U << 30)
#define SOF_IPC4_REPLY			(1U << 29)
#define SOF_IPC4_TYPE_SHIFT		24
#define SOF_IPC4_TYPE_MASK		(0x1fU << SOF_IPC4_TYPE_SHIFT)
#define SOF_IPC4_STATUS_MASK		0x00ffffffU
#define SOF_IPC4_GLB_NOTIFICATION	27U
#define SOF_IPC4_NOTIFY_TYPE_SHIFT	16
#define SOF_IPC4_NOTIFY_TYPE_MASK	(0x1fU << SOF_IPC4_NOTIFY_TYPE_SHIFT)
#define SOF_IPC4_NOTIFY_FW_READY	8U
#define SOF_IPC4_MOD_LARGE_CONFIG_GET	3U
#define SOF_IPC4_CONFIG_PARAM_SHIFT	20
#define SOF_IPC4_CONFIG_SIZE_MASK	0x000fffffU
#define SOF_IPC4_CONFIG_FINAL_BLOCK	(1U << 28)
#define SOF_IPC4_CONFIG_INIT_BLOCK	(1U << 29)
#define SOF_IPC4_BASE_FW_CONFIG		7U
#define SOF_IPC4_BASE_HW_CONFIG		8U

enum sof_ipc4_message_kind {
	SOF_IPC4_MESSAGE_OTHER,
	SOF_IPC4_MESSAGE_FW_READY,
	SOF_IPC4_MESSAGE_REPLY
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
	if ((primary & SOF_IPC4_REPLY) != 0)
		return (SOF_IPC4_MESSAGE_REPLY);
	if ((primary & SOF_IPC4_TARGET_MODULE) == 0 &&
	    (primary & SOF_IPC4_TYPE_MASK) ==
	    (SOF_IPC4_GLB_NOTIFICATION << SOF_IPC4_TYPE_SHIFT) &&
	    (primary & SOF_IPC4_NOTIFY_TYPE_MASK) ==
	    (SOF_IPC4_NOTIFY_FW_READY << SOF_IPC4_NOTIFY_TYPE_SHIFT))
		return (SOF_IPC4_MESSAGE_FW_READY);
	return (SOF_IPC4_MESSAGE_OTHER);
}

#endif