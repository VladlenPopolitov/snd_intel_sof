#include <assert.h>
#include <stdint.h>

#include "../sof_ipc4.h"

int
main(void)
{
	uint32_t notification, primary, extension;
	const uint8_t tuples[] = { 0xff, 1, 0, 0, 0, 3, 0, 0, 0, 9, 8, 7,
	    2, 0, 0, 0, 0, 0, 0, 0 };
	struct sof_ipc4_tlv tlv;
	struct sof_ipc4_request request;
	assert(SOF_IPC4_PIPELINE_RESET == 2U);
	size_t offset;

	assert(SOF_IPC4_HIPCTDD == SOF_IPC4_HIPCTDR + 8);
	assert(SOF_IPC4_HIPCIDD == SOF_IPC4_HIPCIDR + 8);
	assert(SOF_IPC4_HIPCTDA == SOF_IPC4_HIPCTDR + 4);
	assert(SOF_IPC4_HIPCIDA == SOF_IPC4_HIPCIDR + 4);
	notification = (SOF_IPC4_GLB_NOTIFICATION << SOF_IPC4_TYPE_SHIFT) |
	    (SOF_IPC4_NOTIFY_FW_READY << SOF_IPC4_NOTIFY_TYPE_SHIFT);
	assert(notification == 0x1b080000U);
	assert((notification & SOF_IPC4_TYPE_MASK) >> SOF_IPC4_TYPE_SHIFT == 27);
	assert((notification & SOF_IPC4_NOTIFY_TYPE_MASK) >>
	    SOF_IPC4_NOTIFY_TYPE_SHIFT == 8);
	assert(sof_ipc4_classify(notification) == SOF_IPC4_MESSAGE_FW_READY);
	assert(sof_ipc4_classify(notification | 0x80000000U) == SOF_IPC4_MESSAGE_FW_READY);
	assert(sof_ipc4_classify(notification | SOF_IPC4_REPLY) == SOF_IPC4_MESSAGE_REPLY);
	assert(sof_ipc4_classify(notification | SOF_IPC4_TARGET_MODULE) == SOF_IPC4_MESSAGE_OTHER);
	assert(sof_ipc4_classify(notification ^ (1U << SOF_IPC4_NOTIFY_TYPE_SHIFT)) ==
	    SOF_IPC4_MESSAGE_OTHER);
	primary = SOF_IPC4_TARGET_MODULE |
	    (SOF_IPC4_MOD_LARGE_CONFIG_GET << SOF_IPC4_TYPE_SHIFT);
	extension = (SOF_IPC4_BASE_FW_CONFIG << SOF_IPC4_CONFIG_PARAM_SHIFT) |
	    SOF_IPC4_CONFIG_INIT_BLOCK | SOF_IPC4_CONFIG_FINAL_BLOCK;
	assert(primary == 0x43000000U);
	assert(extension == 0x30700000U);
	assert(sof_ipc4_base_config_request(SOF_IPC4_BASE_FW_CONFIG, &request) == 0);
	assert(request.primary == primary && request.extension == extension);
	assert(sof_ipc4_base_config_request(SOF_IPC4_BASE_HW_CONFIG, &request) == 0);
	assert(request.primary == primary && request.extension == 0x30800000U);
	assert(sof_ipc4_base_config_request(0, &request) == -1);
	assert(sof_ipc4_base_config_request(SOF_IPC4_BASE_FW_CONFIG, NULL) == -1);
	offset = 0;
	assert(sof_ipc4_tlv_next(tuples + 1, sizeof(tuples) - 1, &offset, &tlv) == 1);
	assert(tlv.type == 1 && tlv.length == 3 && tlv.data[2] == 7);
	assert(sof_ipc4_tlv_next(tuples + 1, sizeof(tuples) - 1, &offset, &tlv) == 1);
	assert(tlv.type == 2 && tlv.length == 0);
	assert(sof_ipc4_tlv_next(tuples + 1, sizeof(tuples) - 1, &offset, &tlv) == 0);
	offset = 0;
	assert(sof_ipc4_tlv_next(tuples + 1, 7, &offset, &tlv) == -1);
	assert(sof_ipc4_tlv_next(tuples + 1, 10, &offset, &tlv) == -1);
	offset = sizeof(tuples);
	assert(sof_ipc4_tlv_next(tuples, 1, &offset, &tlv) == -1);
	return (0);
}