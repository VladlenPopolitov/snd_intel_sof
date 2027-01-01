/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Vladlen Popolitov
 */

#include "sof.h"
#include "sof_ipc4.h"
#include <sys/sysctl.h>

int sof_debug = 0;
int sof_codec_quirks = 1;
SYSCTL_NODE(_hw, OID_AUTO, snd_intel_sof, CTLFLAG_RD | CTLFLAG_MPSAFE, 0,
	"Intel SOF audio driver");
SYSCTL_INT(_hw_snd_intel_sof, OID_AUTO, debug, CTLFLAG_RWTUN, &sof_debug, 0,
	"Debug verbosity level (0=off, 1=lifecycle, 2=verbose)");
SYSCTL_INT(_hw_snd_intel_sof, OID_AUTO, codec_quirks, CTLFLAG_RDTUN,
    &sof_codec_quirks, 0, "Enable board-specific codec quirks");
SYSCTL_STRING(_hw_snd_intel_sof, OID_AUTO, version, CTLFLAG_RD,
	SND_INTEL_SOF_VERSION, 0, "Driver version");

static char sof_ipc_mode[8] = "auto";
TUNABLE_STR("hw.snd_intel_sof.ipc", sof_ipc_mode, sizeof(sof_ipc_mode));
SYSCTL_STRING(_hw_snd_intel_sof, OID_AUTO, ipc, CTLFLAG_RD,
    sof_ipc_mode, sizeof(sof_ipc_mode), "IPC protocol selection (auto, ipc3, ipc4)");

static int sof_enable = 0;
TUNABLE_INT("hw.snd_intel_sof.enable", &sof_enable);

static int sof_headset_mic_default = -1;
TUNABLE_INT("hw.snd_intel_sof.headset_mic", &sof_headset_mic_default);

static int
sof_headset_mic_sysctl(SYSCTL_HANDLER_ARGS)
{
	struct sof_softc *sc = arg1;
	int mode, err;

	mtx_lock(&sc->mtx);
	mode = sc->saved_headset_mic_mode;
	mtx_unlock(&sc->mtx);
	err = sysctl_handle_int(oidp, &mode, 0, req);
	if (err != 0 || req->newptr == NULL)
		return (err);
	return (sof_hda_codec_set_headset_mode(sc, mode));
}

static char sof_fw_override[128];
TUNABLE_STR("hw.snd_intel_sof.fw", sof_fw_override, sizeof(sof_fw_override));

static char sof_tplg_override[128];
TUNABLE_STR("hw.snd_intel_sof.tplg", sof_tplg_override, sizeof(sof_tplg_override));

static const struct sof_chip_info sof_chips[] = {
	{
		.device_id = PCI_DEVICE_INTEL_CML_LP,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Comet Lake-LP SOF Audio Controller",
		.default_fw = "sof-cml",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_CML_H,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Comet Lake-H SOF Audio Controller",
		.default_fw = "sof-cml",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_ICL_LP,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Ice Lake-LP SOF Audio Controller",
		.default_fw = "sof-icl",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_JSL,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Jasper Lake SOF Audio Controller",
		.default_fw = "sof-jsl",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_TGL_LP,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Tiger Lake-LP SOF Audio Controller",
		.default_fw = "sof-tgl",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_TGL_H,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Tiger Lake-H SOF Audio Controller",
		.default_fw = "sof-tgl",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_ADL_P,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Alder Lake-P SOF Audio Controller",
		.default_fw = "sof-adl",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_ADL_M,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Alder Lake-M SOF Audio Controller",
		.default_fw = "sof-adl",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_ADL_N,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Alder Lake-N SOF Audio Controller",
		.default_fw = "sof-adl",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_RPL_P,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Raptor Lake-P SOF Audio Controller",
		.default_fw = "sof-rpl",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_RPL_S,
		.generation = SOF_GEN_CAVS,
		.default_ipc = SOF_IPC_V3,
		.desc = "Intel Raptor Lake-S SOF Audio Controller",
		.default_fw = "sof-rpl",
		.default_tplg = "sof-hda-generic-2ch",
		.boot_outbox_hint = 0x81000,
		.sram_win_start = 0x80000,
		.sram_win_end = 0xe0000,
	},
	{
		.device_id = PCI_DEVICE_INTEL_MTL,
		.generation = SOF_GEN_ACE1,
		.default_ipc = SOF_IPC_V4,
		.desc = "Intel Meteor Lake SOF Audio Controller (ACE 1.0)",
		.default_fw = "sof-mtl",
		.default_tplg = "sof-hda-generic-2ch",
	},
	{
		.device_id = PCI_DEVICE_INTEL_ARL_S,
		.generation = SOF_GEN_ACE1,
		.default_ipc = SOF_IPC_V4,
		.desc = "Intel Arrow Lake-S SOF Audio Controller (ACE 1.0)",
		.default_fw = "sof-arl",
		.default_tplg = "sof-hda-generic-2ch",
	},
	{
		.device_id = PCI_DEVICE_INTEL_ARL,
		.generation = SOF_GEN_ACE1,
		.default_ipc = SOF_IPC_V4,
		.desc = "Intel Arrow Lake SOF Audio Controller (unverified PCI ID)",
		.default_fw = "sof-arl",
		.default_tplg = "sof-hda-generic-2ch",
	},
	{
		.device_id = PCI_DEVICE_INTEL_LNL,
		.generation = SOF_GEN_ACE2,
		.default_ipc = SOF_IPC_V4,
		.desc = "Intel Lunar Lake SOF Audio Controller (ACE 2.0)",
		.default_fw = "sof-lnl",
		.default_tplg = "sof-hda-generic-2ch",
	},
	{
		.device_id = PCI_DEVICE_INTEL_PTL,
		.generation = SOF_GEN_ACE3,
		.default_ipc = SOF_IPC_V4,
		.desc = "Intel Panther Lake SOF Audio Controller (ACE 3.0)",
		.default_fw = "sof-ptl",
		.default_tplg = "sof-hda-generic-2ch",
	},
};

static const struct sof_chip_info *
sof_lookup_chip(device_t dev)
{
	uint16_t vendor, device;
	size_t i;

	vendor = pci_get_vendor(dev);
	if (vendor != PCI_VENDOR_INTEL)
		return (NULL);

	device = pci_get_device(dev);
	for (i = 0; i < nitems(sof_chips); i++) {
		if (sof_chips[i].device_id == device)
			return (&sof_chips[i]);
	}
	return (NULL);
}

static int
sof_probe(device_t dev)
{
	const struct sof_chip_info *chip;

	chip = sof_lookup_chip(dev);
	if (chip == NULL)
		return (ENXIO);

	if (sof_enable == 0)
		return (ENXIO);
	if (chip->generation != SOF_GEN_CAVS) {
		device_printf(dev,
		    "ACE generation detected; this build lacks the ACE power, ROM, and IPC transport path; declining attach\n");
		return (ENXIO);
	}

	device_set_desc(dev, chip->desc);
	return (BUS_PROBE_SPECIFIC);
}

static void
sof_free_resources(struct sof_softc *sc)
{
	if (sc->irq_ih != NULL) {
		bus_teardown_intr(sc->dev, sc->irq_res, sc->irq_ih);
		sc->irq_ih = NULL;
	}
	if (sc->irq_res != NULL) {
		bus_release_resource(sc->dev, SYS_RES_IRQ, sc->irq_rid,
		    sc->irq_res);
		sc->irq_res = NULL;
	}
	if (sc->irq_rid > 0)
		pci_release_msi(sc->dev);

	if (sc->dsp_res != NULL) {
		bus_release_resource(sc->dev, SYS_RES_MEMORY, sc->dsp_rid,
		    sc->dsp_res);
		sc->dsp_res = NULL;
	}
	if (sc->hda_res != NULL) {
		bus_release_resource(sc->dev, SYS_RES_MEMORY, sc->hda_rid,
		    sc->hda_res);
		sc->hda_res = NULL;
	}
}

static void
sof_intr(void *arg)
{
	struct sof_softc *sc = arg;
	uint32_t status;
	uint8_t stream_status, rirbsts;

	if (sc->ipc_version == SOF_IPC_V4 &&
	    atomic_load_acq_int(&sc->ipc4_irq_armed) != 0) {
		sof_ipc4_intr(sc, true);
	}
	mtx_lock(&sc->mtx);
	if (sc->suspended) {
		mtx_unlock(&sc->mtx);
		return;
	}
	status = sof_hda_read4(sc, SOF_HDA_INTSTS);
	if (status == UINT32_MAX || status == 0) {
		mtx_unlock(&sc->mtx);
		return;
	}
	if (sc->hda_irq_count++ == 0)
		SOF_DBG(sc, "first HDA interrupt status=0x%08x SD7_status=%u\n",
		    status,
		    (bus_read_1(sc->hda_res,
		    SOF_HDA_SD7_BASE + SOF_HDA_SD_STS) & SOF_HDA_SD_STS_MASK) != 0);

	sof_hda_write4(sc, SOF_HDA_INTSTS, status);
	if ((status & SOF_HDA_INTCTL_CIE) != 0) {
		rirbsts = bus_read_1(sc->hda_res, 0x5d) & 0x05;
		if (rirbsts != 0) {
			if ((rirbsts & 0x04) != 0)
				atomic_set_int(&sc->codec.rirb_overrun, 1);
			bus_write_1(sc->hda_res, 0x5d, rirbsts);
			if (sc->codec.hp_available)
				taskqueue_enqueue(taskqueue_thread, &sc->codec.jack_task);
		}
	}
	if ((status & ((1U << 0) | (1U << 7))) == 0) {
		mtx_unlock(&sc->mtx);
		return;
	}

	stream_status = bus_read_1(sc->hda_res,
	    SOF_HDA_SD0_BASE + SOF_HDA_SD_STS);
	if ((stream_status & SOF_HDA_SD_STS_MASK) != 0)
		bus_write_1(sc->hda_res,
		    SOF_HDA_SD0_BASE + SOF_HDA_SD_STS,
		    stream_status & SOF_HDA_SD_STS_MASK);

	stream_status = bus_read_1(sc->hda_res,
	    SOF_HDA_SD7_BASE + SOF_HDA_SD_STS);
	if ((stream_status & SOF_HDA_SD_STS_MASK) != 0)
		bus_write_1(sc->hda_res,
		    SOF_HDA_SD7_BASE + SOF_HDA_SD_STS,
		    stream_status & SOF_HDA_SD_STS_MASK);
	mtx_unlock(&sc->mtx);
}

static int
sof_attach(device_t dev)
{
	struct sof_softc *sc;
	int err, msi_count;

	sc = device_get_softc(dev);
	sc->dev = dev;
	sc->chip = sof_lookup_chip(dev);
	if (strcmp(sof_ipc_mode, "auto") == 0) {
		sc->ipc_version = sc->chip->default_ipc;
		sc->ipc_ops = sc->ipc_version == SOF_IPC_V4 ?
		    &sof_ipc4_ops : &sof_ipc3_ops;
	} else if (strcmp(sof_ipc_mode, "ipc3") == 0) {
		sc->ipc_version = SOF_IPC_V3;
		sc->ipc_ops = &sof_ipc3_ops;
	} else if (strcmp(sof_ipc_mode, "ipc4") == 0) {
		sc->ipc_version = SOF_IPC_V4;
		sc->ipc_ops = &sof_ipc4_ops;
	} else {
		device_printf(dev, "invalid hw.snd_intel_sof.ipc '%s' (expected auto, ipc3, or ipc4)\n",
		    sof_ipc_mode);
		return (EINVAL);
	}
	device_printf(dev, "selected IPC%u (setting %s)\n",
	    (unsigned)sc->ipc_version, sof_ipc_mode);
	mtx_init(&sc->mtx, device_get_nameunit(dev), "snd_sof", MTX_DEF);
	mtx_init(&sc->ipc_mtx, "sof ipc", NULL, MTX_DEF);
	cv_init(&sc->ipc4_cv, "sofipc4");
	cv_init(&sc->quiesce_cv, "sofquiesce");
	sc->saved_vol_left = 75;
	sc->saved_vol_right = 75;
	sc->saved_mic_left = 75;
	sc->saved_mic_right = 75;
	sc->saved_headset_mic_mode = sof_headset_mic_default >= -1 &&
	    sof_headset_mic_default <= 1 ? sof_headset_mic_default : -1;

	if (pci_get_powerstate(dev) != PCI_POWERSTATE_D0)
		pci_set_powerstate(dev, PCI_POWERSTATE_D0);
	pci_enable_busmaster(dev);

	sc->hda_rid = SOF_HDA_BAR;
	sc->hda_res = bus_alloc_resource_any(dev, SYS_RES_MEMORY, &sc->hda_rid,
	    RF_ACTIVE);
	if (sc->hda_res == NULL) {
		device_printf(dev, "failed to map HDA BAR0\n");
		err = ENXIO;
		goto fail;
	}

	sc->dsp_rid = SOF_DSP_BAR;
	sc->dsp_res = bus_alloc_resource_any(dev, SYS_RES_MEMORY, &sc->dsp_rid,
	    RF_ACTIVE);
	if (sc->dsp_res == NULL) {
		device_printf(dev, "failed to map DSP BAR4\n");
		err = ENXIO;
		goto fail;
	}

	msi_count = 1;
	if (pci_alloc_msi(dev, &msi_count) == 0) {
		sc->irq_rid = 1;
	} else {
		sc->irq_rid = 0;
	}
	sc->irq_res = bus_alloc_resource_any(dev, SYS_RES_IRQ, &sc->irq_rid,
	    RF_ACTIVE | (sc->irq_rid == 0 ? RF_SHAREABLE : 0));
	if (sc->irq_res == NULL) {
		device_printf(dev, "failed to allocate IRQ\n");
		err = ENXIO;
		goto fail;
	}
	err = bus_setup_intr(dev, sc->irq_res, INTR_TYPE_AV | INTR_MPSAFE,
	    NULL, sof_intr, sc, &sc->irq_ih);
	if (err != 0) {
		device_printf(dev, "failed to setup HDA interrupt: %d\n", err);
		goto fail;
	}

	err = sof_dsp_init(sc, sof_fw_override, sof_tplg_override);
	if (err != 0) {
		device_printf(dev, "DSP initialization failed: %d\n", err);
		goto fail;
	}

	err = sof_hda_codec_init(sc);
	if (err != 0)
		device_printf(dev, "HDA codec CORB/RIRB init failed: %d\n", err);
	else
		(void)sof_hda_codec_probe(sc);
	if (sc->ipc_version != SOF_IPC_V4)
		sof_dsp_hda_capture_diagnostic(sc);

	err = sof_pcm_attach(sc);
	if (err != 0) {
		device_printf(dev, "PCM attach failed: %d\n", err);
		sof_hda_codec_fini(sc);
		sof_dsp_fini(sc);
		goto fail;
	}
	sysctl_ctx_init(&sc->headset_sysctl_ctx);
	if (SYSCTL_ADD_PROC(&sc->headset_sysctl_ctx,
	    SYSCTL_STATIC_CHILDREN(_hw_snd_intel_sof), OID_AUTO, "headset_mic",
	    CTLTYPE_INT | CTLFLAG_RWTUN | CTLFLAG_MPSAFE, sc, 0,
	    sof_headset_mic_sysctl, "I", "Headset microphone mode (-1 auto, 0 DMIC, 1 headset)") == NULL) {
		device_printf(dev, "headset microphone sysctl unavailable\n");
		(void)sysctl_ctx_free(&sc->headset_sysctl_ctx);
		(void)sof_pcm_detach(sc);
		sof_hda_codec_fini(sc);
		sof_dsp_fini(sc);
		err = ENOMEM;
		goto fail;
	}

	device_printf(dev, "SOF IPC%u v" SND_INTEL_SOF_VERSION
	    " attached (%s)\n", (unsigned)sc->ipc_version,
	    sc->ipc_version == SOF_IPC_V4 ? "playback ready" :
	    "DMIC capture + playback ready");
	return (0);

fail:
	sof_free_resources(sc);
	cv_destroy(&sc->quiesce_cv);
	cv_destroy(&sc->ipc4_cv);
	mtx_destroy(&sc->ipc_mtx);
	mtx_destroy(&sc->mtx);
	return (err);
}

static int
sof_detach(device_t dev)
{
	struct sof_softc *sc;
	int err;

	sc = device_get_softc(dev);

	err = sof_pcm_detach(sc);
	if (err != 0)
		return (err);
	err = sysctl_ctx_free(&sc->headset_sysctl_ctx);
	if (err != 0)
		return (err);

	sof_hda_codec_fini(sc);
	if (sc->codec.initialized)
		return (EBUSY);
	sof_dsp_fini(sc);
	sof_free_resources(sc);
	cv_destroy(&sc->quiesce_cv);
	cv_destroy(&sc->ipc4_cv);
	mtx_destroy(&sc->ipc_mtx);
	mtx_destroy(&sc->mtx);

	return (0);
}

static int
sof_suspend(device_t dev)
{
	struct sof_softc *sc = device_get_softc(dev);
	int err;

	if (sc->ipc_version == SOF_IPC_V4)
		return (EOPNOTSUPP);
	err = sof_pcm_suspend(sc);
	if (err == 0)
		err = sof_dsp_suspend(sc);
	if (err != 0)
		device_printf(dev, "suspend failed: %d; PCM remains quiesced\n", err);
	return (err);
}

static int
sof_resume(device_t dev)
{
	struct sof_softc *sc = device_get_softc(dev);
	int err;

	if (!sc->suspended)
		return (0);
	if (pci_get_powerstate(dev) != PCI_POWERSTATE_D0)
		pci_set_powerstate(dev, PCI_POWERSTATE_D0);
	pci_enable_busmaster(dev);
	err = sof_dsp_resume(sc);
	if (err == 0) {
		err = sof_pcm_resume(sc);
		if (err != 0)
			(void)sof_dsp_suspend(sc);
	}
	if (err != 0)
		device_printf(dev, "resume failed: %d; PCM remains quiesced\n", err);
	return (err);
}

static device_method_t sof_methods[] = {
	DEVMETHOD(device_probe,		sof_probe),
	DEVMETHOD(device_attach,	sof_attach),
	DEVMETHOD(device_detach,	sof_detach),
	DEVMETHOD(device_suspend,	sof_suspend),
	DEVMETHOD(device_resume,	sof_resume),
	DEVMETHOD_END
};

static driver_t sof_driver = {
	"pcm",
	sof_methods,
	sizeof(struct sof_softc),
};

DRIVER_MODULE(snd_intel_sof, pci, sof_driver, NULL, NULL);
MODULE_DEPEND(snd_intel_sof, firmware, 1, 1, 1);
MODULE_DEPEND(snd_intel_sof, acpi, 1, 1, 1);
MODULE_VERSION(snd_intel_sof, 1);
