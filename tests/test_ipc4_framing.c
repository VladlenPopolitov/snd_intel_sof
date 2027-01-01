#include <assert.h>
#include <stdint.h>
#include <string.h>

#include "../sof_ipc4.h"

int
main(void)
{
	uint32_t notification, primary, extension;
	const uint8_t tuples[] = { 0xff, 1, 0, 0, 0, 3, 0, 0, 0, 9, 8, 7,
	    2, 0, 0, 0, 0, 0, 0, 0 };
	struct ipc4_module_large_config expected;
	union ipc4_notification_header notification_header;
	struct sof_ipc4_tlv tlv;
	struct sof_ipc4_request request;
	struct sof_ipc4_module module;
	struct sof_ipc4_module_config config;
	size_t offset;
	unsigned percent;

	assert(sof_ipc4_capture_gain(0) == 0);
	assert(sof_ipc4_capture_gain(75) == 0x5a82799aU);
	assert(sof_ipc4_capture_gain(100) == 0x7fffffffU);
	assert(sof_ipc4_capture_gain(101) == 0x7fffffffU);
	for (percent = 1; percent <= 100; percent++)
		assert(sof_ipc4_capture_gain(percent) >= sof_ipc4_capture_gain(percent - 1));
	assert(SOF_IPC4_PIPELINE_STATE_RESET == 2U);
	assert(SOF_IPC4_HIPCTDD == SOF_IPC4_HIPCTDR + 8);
	assert(SOF_IPC4_HIPCIDD == SOF_IPC4_HIPCIDR + 8);
	assert(SOF_IPC4_HIPCTDA == SOF_IPC4_HIPCTDR + 4);
	assert(SOF_IPC4_HIPCIDA == SOF_IPC4_HIPCIDR + 4);
	memset(&notification_header, 0, sizeof(notification_header));
	notification_header.r.type = SOF_IPC4_GLB_NOTIFICATION;
	notification_header.r.notif_type = SOF_IPC4_NOTIFY_FW_READY;
	notification = notification_header.dat;
	assert(notification == SOF_IPC4_FW_READY);
	assert(notification_header.r.type == SOF_IPC4_GLB_NOTIFICATION);
	assert(notification_header.r.notif_type == SOF_IPC4_NOTIFY_FW_READY);
	assert(sof_ipc4_classify(notification) == SOF_IPC4_MESSAGE_FW_READY);
	notification_header.r._reserved_0 = 1;
	assert(sof_ipc4_classify(notification_header.dat) == SOF_IPC4_MESSAGE_FW_READY);
	notification_header.r._reserved_0 = 0;
	notification_header.r.rsp = SOF_IPC4_MESSAGE_DIR_MSG_REPLY;
	assert(sof_ipc4_classify(notification_header.dat) == SOF_IPC4_MESSAGE_REPLY);
	notification_header.r.rsp = SOF_IPC4_MESSAGE_DIR_MSG_REQUEST;
	notification_header.r.msg_tgt = SOF_IPC4_MESSAGE_TARGET_MODULE_MSG;
	assert(sof_ipc4_classify(notification_header.dat) == SOF_IPC4_MESSAGE_OTHER);
	notification_header.r.msg_tgt = SOF_IPC4_MESSAGE_TARGET_FW_GEN_MSG;
	notification_header.r.notif_type ^= 1U;
	assert(sof_ipc4_classify(notification_header.dat) ==
	    SOF_IPC4_MESSAGE_OTHER);
	memset(&expected, 0, sizeof(expected));
	expected.primary.r.type = SOF_IPC4_MOD_LARGE_CONFIG_GET;
	expected.primary.r.msg_tgt = SOF_IPC4_MESSAGE_TARGET_MODULE_MSG;
	expected.extension.r.large_param_id = IPC4_FW_CONFIG;
	expected.extension.r.init_block = 1;
	expected.extension.r.final_block = 1;
	primary = expected.primary.dat;
	extension = expected.extension.dat;
	assert(primary == 0x43000000U);
	assert(extension == 0x30700000U);
	assert(sof_ipc4_base_config_request(IPC4_FW_CONFIG, &request) == 0);
	assert(request.primary == primary && request.extension == extension);
	assert(sof_ipc4_base_config_request(IPC4_HW_CONFIG_GET, &request) == 0);
	assert(request.primary == primary && request.extension == 0x30800000U);
	assert(sof_ipc4_base_config_request(0, &request) == -1);
	assert(sof_ipc4_base_config_request(IPC4_FW_CONFIG, NULL) == -1);
	memset(&module, 0, sizeof(module));
	memset(&config, 0, sizeof(config));
	module.module_id = 0x1234;
	module.instance_id = 0x56;
	config.data = tuples;
	config.param_id = 0x78;
	config.size = 788;
	assert(sof_ipc4_module_config_request(&module, &config, &request) == 0);
	assert(request.primary == 0x44561234U);
	assert(request.extension == 0x37800314U);
	config.size = SOF_IPC4_MAILBOX_SIZE + 1;
	assert(sof_ipc4_module_config_request(&module, &config, &request) != 0);
	config.size = 1;
	config.param_id = 256;
	assert(sof_ipc4_module_config_request(&module, &config, &request) != 0);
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