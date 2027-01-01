#include "sof_ipc4.h"
#ifdef _KERNEL
#include "sof.h"
#endif

int
sof_ipc4_base_config_request(uint32_t parameter, struct sof_ipc4_request *request)
{
	if (request == NULL || (parameter != SOF_IPC4_BASE_FW_CONFIG &&
	    parameter != SOF_IPC4_BASE_HW_CONFIG))
		return (-1);
	request->primary = SOF_IPC4_TARGET_MODULE |
	    (SOF_IPC4_MOD_LARGE_CONFIG_GET << SOF_IPC4_TYPE_SHIFT);
	request->extension = (parameter << SOF_IPC4_CONFIG_PARAM_SHIFT) |
	    SOF_IPC4_CONFIG_INIT_BLOCK | SOF_IPC4_CONFIG_FINAL_BLOCK;
	return (0);
}

#ifdef _KERNEL
void
sof_ipc4_intr(struct sof_softc *sc, bool from_irq)
{
	uint32_t primary, extension, size, acknowledge;
	bus_size_t bar_size;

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
			if ((primary & (SOF_IPC4_TARGET_MODULE | SOF_IPC4_TYPE_MASK)) !=
			    (sc->ipc4_request_primary &
			    (SOF_IPC4_TARGET_MODULE | SOF_IPC4_TYPE_MASK))) {
				sc->ipc4_reply_error = EPROTO;
			} else if ((primary & SOF_IPC4_STATUS_MASK) != 0) {
				sc->ipc4_reply_error = EIO;
			} else if ((extension & (0xffU << SOF_IPC4_CONFIG_PARAM_SHIFT)) !=
			    (sc->ipc4_request_ext & (0xffU << SOF_IPC4_CONFIG_PARAM_SHIFT)) ||
			    (extension & SOF_IPC4_CONFIG_FINAL_BLOCK) == 0) {
				sc->ipc4_reply_error = EPROTO;
			} else {
				size = extension & SOF_IPC4_CONFIG_SIZE_MASK;
				bar_size = rman_get_size(sc->dsp_res);
				if (size > sizeof(sc->ipc4_reply_data) ||
				    sc->ipc_outbox_off > bar_size ||
				    size > bar_size - sc->ipc_outbox_off) {
					sc->ipc4_reply_error = EMSGSIZE;
				} else {
					bus_read_region_1(sc->dsp_res, sc->ipc_outbox_off,
					    sc->ipc4_reply_data, size);
					sc->ipc4_reply_size = size;
				}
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
	    (primary & (SOF_DSP_IPC_BUSY | SOF_IPC4_REPLY)) != 0)
		return (EINVAL);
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
		if ((unsigned int)ticks - start >= (unsigned int)hz) {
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
		if (parameter == SOF_IPC4_BASE_FW_CONFIG && tlv.type == 0 &&
		    tlv.length == 8) {
			SOF_INFO(sc, "IPC4 FW_CONFIG version=%u.%u.%u.%u\n",
			    (unsigned)(tlv.data[0] | tlv.data[1] << 8),
			    (unsigned)(tlv.data[2] | tlv.data[3] << 8),
			    (unsigned)(tlv.data[4] | tlv.data[5] << 8),
			    (unsigned)(tlv.data[6] | tlv.data[7] << 8));
		} else if (tlv.length == sizeof(uint32_t)) {
			SOF_INFO(sc, "IPC4 %s_CONFIG type=%u value=%u\n",
			    parameter == SOF_IPC4_BASE_FW_CONFIG ? "FW" : "HW",
			    tlv.type, sof_ipc4_read_le32(tlv.data));
		}
	}
	if (next < 0 || count == 0) {
		error = EPROTO;
		goto out;
	}
	SOF_INFO(sc, "IPC4 %s_CONFIG: %zu bytes, %u TLVs\n",
	    parameter == SOF_IPC4_BASE_FW_CONFIG ? "FW" : "HW", size, count);
out:
	free(data, M_DEVBUF);
	return (error);
}

static int
sof_ipc4_tplg_init(struct sof_softc *sc)
{
	int error;

	error = sof_ipc4_query_config(sc, SOF_IPC4_BASE_FW_CONFIG);
	if (error == 0)
		error = sof_ipc4_query_config(sc, SOF_IPC4_BASE_HW_CONFIG);
	if (error == 0)
		SOF_INFO(sc, "IPC4 doorbell interrupts=%u\n",
		    atomic_load_acq_int(&sc->ipc4_irq_count));
	return (error);
}

static void
sof_ipc4_tplg_fini(struct sof_softc *sc)
{
	(void)sc;
}

static int
sof_ipc4_set_capture_gain(struct sof_softc *sc, unsigned left, unsigned right)
{
	(void)sc;
	(void)left;
	(void)right;
	return (EOPNOTSUPP);
}

const struct sof_ipc_ops sof_ipc4_ops = {
	.tplg_init = sof_ipc4_tplg_init,
	.tplg_fini = sof_ipc4_tplg_fini,
	.set_capture_gain = sof_ipc4_set_capture_gain,
	.quirks = NULL,
};
#endif