/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Vladlen Popolitov
 */

#include "sof.h"

#include "channel_if.h"
#include "mixer_if.h"

#define SOF_PCM_POLL_HZ			200U
#define SOF_PCM_DEFAULT_PERIOD_MS	10U
#define SOF_PCM_MIN_PERIOD_MS		4U
#define SOF_PCM_DEFAULT_PERIODS		16U
#define SOF_PCM_MIN_PERIODS		4U
#define SOF_PCM_MAX_PERIODS		64U
#define SOF_PCM_BLK_ALIGN		64U
#define SOF_BITS_PER_BYTE		8U
#define SOF_MS_PER_SEC			1000U

struct sof_pcm_chan {
	struct sof_softc	*sc;
	struct pcm_channel	*channel;
	struct snd_dbuf		*buffer;
	struct callout		poll_callout;
	struct pcmchan_caps	caps;
	uint32_t		fmts[2];
	uint32_t		sample_rate;
	uint32_t		channels;
	uint32_t		frame_bytes;
	uint32_t		blksz;
	uint32_t		blkcnt;
	uint32_t		bufsize;
	uint32_t		base_pos;
	uint32_t		poll_ticks;
	uint32_t		poll_generation;
	int			direction;
	bool			running;
	bool			was_running;
};

static bool
sof_pcm_op_enter(struct sof_softc *sc)
{
	bool allowed;

	mtx_lock(&sc->mtx);
	allowed = !sc->suspended;
	if (allowed)
		sc->active_ops++;
	mtx_unlock(&sc->mtx);
	return (allowed);
}

static void
sof_pcm_op_exit(struct sof_softc *sc)
{
	mtx_lock(&sc->mtx);
	if (--sc->active_ops == 0)
		cv_broadcast(&sc->quiesce_cv);
	mtx_unlock(&sc->mtx);
}

static uint32_t
sof_pcm_active_format(const struct sof_softc *sc)
{
	uint32_t afmt;

	afmt = (sc->dmic_fifo_bits == 32) ? AFMT_S32_LE : AFMT_S16_LE;
	return (SND_FORMAT(afmt, sc->dmic_channels, 0));
}

static void
sof_pcm_play_poll(void *arg)
{
	struct sof_pcm_chan *ch = arg;
	struct sof_softc *sc = ch->sc;
	uint32_t host_posn, llp, generation;

	if (!ch->running || sc->suspended)
		return;
	generation = ch->poll_generation;

	if (sof_debug >= 2 && ++ch->poll_ticks % SOF_PCM_POLL_HZ == 0) {
		host_posn = UINT32_MAX;
		llp = sc->play_link_stream_off != 0 ?
		    sof_hda_read4(sc, sc->play_link_stream_off + 8) : UINT32_MAX;
		if (sc->play_stream_off != 0 && sc->play_posn_offset != UINT32_MAX)
			host_posn = sof_dsp_read4(sc, sc->play_stream_off +
			    sc->play_posn_offset + offsetof(struct sof_ipc_stream_posn,
			    host_posn));
		SOF_TRACE(sc, "t=%ju pcm playback chn_intr call LPIB=%u DPIB=%u LLP=%u host_posn=%u SD_CTL=0x%x SD_STS=0x%x\n",
		    (uintmax_t)time_uptime,
		    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_LPIB),
		    sof_hda_read4(sc, 0x1164), llp, host_posn,
		    sof_hda_read4(sc, SOF_HDA_SD7_BASE + SOF_HDA_SD_CTL),
		    bus_read_1(sc->hda_res, SOF_HDA_SD7_BASE + SOF_HDA_SD_STS));
	}

	mtx_unlock(&sc->mtx);
	chn_intr(ch->channel);
	mtx_lock(&sc->mtx);
	if (!sc->suspended && ch->running && generation == ch->poll_generation) {
		bus_dmamap_sync(sc->play_dma_tag, sc->play_dma_map,
		    BUS_DMASYNC_PREWRITE);
		callout_reset(&ch->poll_callout, MAX(1, hz / SOF_PCM_POLL_HZ),
		    sof_pcm_play_poll, ch);
	}
}

static void
sof_pcm_poll(void *arg)
{
	struct sof_pcm_chan *ch = arg;
	uint32_t generation;

	if (!ch->running || ch->sc->suspended)
		return;
	generation = ch->poll_generation;

	if (sof_debug >= 2 && ++ch->poll_ticks % SOF_PCM_POLL_HZ == 0) {
		SOF_TRACE(ch->sc, "capture progress: base=%u raw=%u LPIB=%u SD_CTL=0x%x SD_STS=0x%x SPIBCTL=0x%x SPIB0=0x%x IRQs=%u INTSTS=0x%x\n",
		    ch->base_pos, sof_dsp_capture_rawpos(ch->sc),
		    sof_hda_read4(ch->sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_LPIB),
		    sof_hda_read4(ch->sc, SOF_HDA_SD0_BASE + SOF_HDA_SD_CTL),
		    bus_read_1(ch->sc->hda_res,
		    SOF_HDA_SD0_BASE + SOF_HDA_SD_STS),
		    sof_hda_read4(ch->sc, SOF_HDA_SPIBCTL),
		    sof_hda_read4(ch->sc, SOF_HDA_SPIB(0)),
		    ch->sc->hda_irq_count,
		    sof_hda_read4(ch->sc, SOF_HDA_INTSTS));
	}

	mtx_unlock(&ch->sc->mtx);
	chn_intr(ch->channel);
	mtx_lock(&ch->sc->mtx);
	if (!ch->sc->suspended && ch->running && generation == ch->poll_generation)
		callout_reset(&ch->poll_callout, MAX(1, hz / SOF_PCM_POLL_HZ),
		    sof_pcm_poll, ch);
}

static void *
sof_chan_init(kobj_t obj, void *devinfo, struct snd_dbuf *b,
    struct pcm_channel *c, int dir)
{
	struct sof_softc *sc = devinfo;
	struct sof_pcm_chan *ch;
	void *ring_kva;
	uint32_t sample_bytes;

	if ((dir == PCMDIR_REC && !sc->dmic_streaming) ||
	    (dir == PCMDIR_PLAY && (!sc->play_pipe_ready ||
	    sof_dsp_playback_buffer(sc) == NULL)) ||
	    (dir != PCMDIR_REC && dir != PCMDIR_PLAY))
		return (NULL);

	ch = malloc(sizeof(*ch), M_DEVBUF, M_WAITOK | M_ZERO);
	ch->sc = sc;
	ch->channel = c;
	ch->buffer = b;
	ch->direction = dir;

	ch->sample_rate = (dir == PCMDIR_PLAY) ? SOF_DEFAULT_SAMPLE_RATE :
	    (sc->dmic_fifo_fs != 0) ?
	    sc->dmic_fifo_fs : SOF_DEFAULT_SAMPLE_RATE;
	ch->channels = (dir == PCMDIR_PLAY) ? SOF_DEFAULT_CHANNELS :
	    (sc->dmic_channels != 0) ?
	    sc->dmic_channels : SOF_DEFAULT_CHANNELS;
	sample_bytes = (dir == PCMDIR_PLAY) ? 4 : ((sc->dmic_fifo_bits != 0) ?
	    sc->dmic_fifo_bits : SOF_DEFAULT_SAMPLE_BITS) / SOF_BITS_PER_BYTE;
	ch->frame_bytes = sample_bytes * ch->channels;

	ch->fmts[0] = (dir == PCMDIR_PLAY) ?
	    SND_FORMAT(AFMT_S32_LE, SOF_DEFAULT_CHANNELS, 0) :
	    sof_pcm_active_format(sc);
	ch->fmts[1] = 0;
	ch->caps.minspeed = ch->sample_rate;
	ch->caps.maxspeed = ch->sample_rate;
	ch->caps.fmtlist = ch->fmts;
	ch->caps.caps = 0;

	ch->blkcnt = (dir == PCMDIR_PLAY) ? SOF_DMA_AUDIO_SIZE / PAGE_SIZE :
	    SOF_PCM_DEFAULT_PERIODS;
	ch->blksz = SOF_DMA_AUDIO_SIZE / ch->blkcnt;
	ch->bufsize = SOF_DMA_AUDIO_SIZE;

	callout_init_mtx(&ch->poll_callout, &sc->mtx, 0);

	ring_kva = (dir == PCMDIR_PLAY) ? sof_dsp_playback_buffer(sc) :
	    (uint8_t *)sc->dma_kva + sc->dma_audio_off;
	if (sndbuf_setup(ch->buffer, ring_kva, SOF_DMA_AUDIO_SIZE) != 0) {
		free(ch, M_DEVBUF);
		return (NULL);
	}
	sndbuf_resize(ch->buffer, ch->blkcnt, ch->blksz);
	mtx_lock(&sc->mtx);
	if (dir == PCMDIR_PLAY)
		sc->play_chan = ch;
	else
		sc->rec_chan = ch;
	mtx_unlock(&sc->mtx);

	return (ch);
}

static int
sof_chan_free(kobj_t obj, void *data)
{
	struct sof_pcm_chan *ch = data;

	mtx_lock(&ch->sc->mtx);
	while (ch->sc->quiescing)
		cv_wait(&ch->sc->quiesce_cv, &ch->sc->mtx);
	ch->running = false;
	callout_stop(&ch->poll_callout);
	if (ch->direction == PCMDIR_PLAY)
		ch->sc->play_chan = NULL;
	else
		ch->sc->rec_chan = NULL;
	mtx_unlock(&ch->sc->mtx);

	callout_drain(&ch->poll_callout);
	free(ch, M_DEVBUF);
	return (0);
}

static int
sof_chan_setformat(kobj_t obj, void *data, uint32_t format)
{
	struct sof_pcm_chan *ch = data;

	if (format != ch->fmts[0])
		return (EINVAL);
	return (0);
}

static uint32_t
sof_chan_setspeed(kobj_t obj, void *data, uint32_t speed)
{
	struct sof_pcm_chan *ch = data;

	return (ch->sample_rate);
}

static uint32_t
sof_chan_setblocksize(kobj_t obj, void *data, uint32_t blocksize)
{
	struct sof_pcm_chan *ch = data;
	uint32_t min_blksz, blkcnt;

	if (ch->direction == PCMDIR_PLAY) {
		ch->blkcnt = SOF_DMA_AUDIO_SIZE / PAGE_SIZE;
		ch->blksz = PAGE_SIZE;
		ch->bufsize = SOF_DMA_AUDIO_SIZE;
		sndbuf_resize(ch->buffer, ch->blkcnt, ch->blksz);
		return (ch->blksz);
	}

	min_blksz = roundup((ch->sample_rate / SOF_MS_PER_SEC) *
	    SOF_PCM_MIN_PERIOD_MS * ch->frame_bytes, SOF_PCM_BLK_ALIGN);
	blocksize = MAX(blocksize, min_blksz);
	blkcnt = SOF_DMA_AUDIO_SIZE / blocksize;
	blkcnt = MIN(MAX(blkcnt, SOF_PCM_MIN_PERIODS), SOF_PCM_MAX_PERIODS);
	while (blkcnt > SOF_PCM_MIN_PERIODS &&
	    SOF_DMA_AUDIO_SIZE % blkcnt != 0)
		blkcnt--;
	if (SOF_DMA_AUDIO_SIZE % blkcnt != 0)
		blkcnt = SOF_RING_PERIODS;

	ch->blksz = blocksize;
	ch->blkcnt = blkcnt;
	ch->blksz = SOF_DMA_AUDIO_SIZE / ch->blkcnt;
	ch->bufsize = SOF_DMA_AUDIO_SIZE;
	sndbuf_resize(ch->buffer, ch->blkcnt, ch->blksz);

	return (ch->blksz);
}

static int
sof_chan_trigger(kobj_t obj, void *data, int go)
{
	struct sof_pcm_chan *ch = data;
	struct sof_softc *sc = ch->sc;
	uint32_t raw_pos;
	int err;

	if (!PCMTRIG_COMMON(go))
		return (0);
	if (!sof_pcm_op_enter(sc)) {
		if (go == PCMTRIG_STOP || go == PCMTRIG_ABORT) {
			mtx_lock(&sc->mtx);
			ch->was_running = false;
			ch->running = false;
			ch->poll_generation++;
			callout_stop(&ch->poll_callout);
			mtx_unlock(&sc->mtx);
			return (0);
		}
		return (EBUSY);
	}
	err = 0;

	switch (go) {
	case PCMTRIG_START:
		if (ch->direction == PCMDIR_PLAY) {
			SOF_DBG(sc, "t=%ju pcm playback TRIG_START entry\n",
			    (uintmax_t)time_uptime);
			if (!ch->running) {
				err = sof_dsp_playback_start(sc);
				SOF_DBG(sc, "t=%ju pcm playback start return result=%d\n",
				    (uintmax_t)time_uptime, err);
				if (err != 0)
					break;
				mtx_lock(&sc->mtx);
				ch->base_pos = 0;
				ch->poll_generation++;
				ch->running = true;
				callout_reset(&ch->poll_callout,
				    MAX(1, hz / SOF_PCM_POLL_HZ), sof_pcm_play_poll, ch);
				mtx_unlock(&sc->mtx);
			}
			break;
		}
		if (!sc->dmic_streaming) {
			err = ENXIO;
			break;
		}
		if (!ch->running) {
			raw_pos = sof_dsp_capture_rawpos(sc);
			mtx_lock(&sc->mtx);
			ch->base_pos = raw_pos & ~(ch->frame_bytes - 1U);
			ch->poll_generation++;
			ch->running = true;
			callout_reset(&ch->poll_callout,
			    MAX(1, hz / SOF_PCM_POLL_HZ), sof_pcm_poll, ch);
			mtx_unlock(&sc->mtx);
		}
		break;

	case PCMTRIG_STOP:
	case PCMTRIG_ABORT:
		mtx_lock(&sc->mtx);
		ch->running = false;
		ch->poll_generation++;
		callout_stop(&ch->poll_callout);
		mtx_unlock(&sc->mtx);
		if (ch->direction == PCMDIR_PLAY) {
			if (sof_debug >= 1)
				sof_dsp_dump_trace_window(sc);
			sof_dsp_playback_stop(sc);
		}
		break;

	default:
		break;
	}
	sof_pcm_op_exit(sc);
	return (err);
}

static uint32_t
sof_chan_getptr(kobj_t obj, void *data)
{
	struct sof_pcm_chan *ch = data;
	uint32_t raw_pos, delta;

	if (!sof_pcm_op_enter(ch->sc))
		return (0);
	if (!ch->running || ch->bufsize == 0) {
		sof_pcm_op_exit(ch->sc);
		return (0);
	}

	if (ch->direction == PCMDIR_PLAY) {
		bus_dmamap_sync(ch->sc->play_dma_tag, ch->sc->play_dma_map,
		    BUS_DMASYNC_PREWRITE);
		raw_pos = sof_dsp_playback_rawpos(ch->sc) % ch->bufsize;
		sof_pcm_op_exit(ch->sc);
		return (raw_pos);
	}
	raw_pos = sof_dsp_capture_rawpos(ch->sc);
	delta = (raw_pos + SOF_DMA_AUDIO_SIZE - ch->base_pos) %
	    SOF_DMA_AUDIO_SIZE;
	sof_pcm_op_exit(ch->sc);
	return (delta % ch->bufsize);
}

static struct pcmchan_caps *
sof_chan_getcaps(kobj_t obj, void *data)
{
	struct sof_pcm_chan *ch = data;

	return (&ch->caps);
}

static kobj_method_t sof_chan_methods[] = {
	KOBJMETHOD(channel_init,		sof_chan_init),
	KOBJMETHOD(channel_free,		sof_chan_free),
	KOBJMETHOD(channel_setformat,		sof_chan_setformat),
	KOBJMETHOD(channel_setspeed,		sof_chan_setspeed),
	KOBJMETHOD(channel_setblocksize,	sof_chan_setblocksize),
	KOBJMETHOD(channel_trigger,		sof_chan_trigger),
	KOBJMETHOD(channel_getptr,		sof_chan_getptr),
	KOBJMETHOD(channel_getcaps,		sof_chan_getcaps),
	KOBJMETHOD_END
};
CHANNEL_DECLARE(sof_chan);

int
sof_pcm_suspend(struct sof_softc *sc)
{
	struct sof_pcm_chan *play, *rec;

	mtx_lock(&sc->mtx);
	if (sc->suspended) {
		mtx_unlock(&sc->mtx);
		return (EBUSY);
	}
	sof_hda_write4(sc, SOF_HDA_INTCTL, 0);
	sc->suspended = true;
	sc->quiescing = true;
	while (sc->active_ops != 0)
		cv_wait(&sc->quiesce_cv, &sc->mtx);
	play = sc->play_chan;
	rec = sc->rec_chan;
	if (play != NULL) {
		play->was_running = play->running;
		play->running = false;
		play->poll_generation++;
		callout_stop(&play->poll_callout);
	}
	if (rec != NULL) {
		rec->was_running = rec->running;
		rec->running = false;
		rec->poll_generation++;
		callout_stop(&rec->poll_callout);
	}
	mtx_unlock(&sc->mtx);
	if (play != NULL)
		callout_drain(&play->poll_callout);
	if (rec != NULL)
		callout_drain(&rec->poll_callout);
	mtx_lock(&sc->mtx);
	sc->quiescing = false;
	cv_broadcast(&sc->quiesce_cv);
	mtx_unlock(&sc->mtx);
	return (0);
}

int
sof_pcm_resume(struct sof_softc *sc)
{
	struct sof_pcm_chan *play, *rec;
	bool restart_play;
	unsigned mic_left, mic_right;
	int err;

	mtx_lock(&sc->mtx);
	sc->quiescing = true;
	play = sc->play_chan;
	rec = sc->rec_chan;
	restart_play = play != NULL && play->was_running;
	mtx_unlock(&sc->mtx);
	err = restart_play ? sof_dsp_playback_start(sc) : 0;
	mtx_lock(&sc->mtx);
	while (err == 0 && sc->dmic_pga_comp_id != 0) {
		mic_left = sc->saved_mic_left;
		mic_right = sc->saved_mic_right;
		mtx_unlock(&sc->mtx);
		err = sof_ipc_set_dmic_gain(sc, mic_left, mic_right);
		if (err == 0)
			sof_hda_codec_set_mic_gain(sc, mic_left, mic_right);
		mtx_lock(&sc->mtx);
		if (mic_left == sc->saved_mic_left &&
		    mic_right == sc->saved_mic_right)
			break;
	}
	if (err == 0 && restart_play && !play->was_running) {
		mtx_unlock(&sc->mtx);
		sof_dsp_playback_stop(sc);
		mtx_lock(&sc->mtx);
	}
	if (err == 0) {
		if (rec != NULL && rec->was_running && sc->dmic_streaming) {
			rec->base_pos = sof_dsp_capture_rawpos(sc) &
			    ~(rec->frame_bytes - 1U);
			rec->running = true;
			rec->poll_generation++;
			callout_reset(&rec->poll_callout, MAX(1, hz / SOF_PCM_POLL_HZ),
			    sof_pcm_poll, rec);
		}
		if (play != NULL && play->was_running && restart_play) {
			play->base_pos = 0;
			play->running = true;
			play->poll_generation++;
			callout_reset(&play->poll_callout, MAX(1, hz / SOF_PCM_POLL_HZ),
			    sof_pcm_play_poll, play);
		}
		sc->suspended = false;
		sof_hda_write4(sc, SOF_HDA_INTCTL,
		    SOF_HDA_INTCTL_GIE | (1U << 0) | (1U << 7) |
		    (sc->codec.hp_unsol ? SOF_HDA_INTCTL_CIE : 0));
		if (sc->codec.hp_unsol)
			taskqueue_enqueue(taskqueue_thread, &sc->codec.jack_task);
	}
	sc->quiescing = false;
	cv_broadcast(&sc->quiesce_cv);
	mtx_unlock(&sc->mtx);
	return (err);
}

static int
sof_mixer_init(struct snd_mixer *m)
{
	struct sof_softc *sc = mix_getdevinfo(m);
	unsigned left, right;

	mix_setdevs(m, SOUND_MASK_MIC | SOUND_MASK_RECLEV | SOUND_MASK_PCM |
	    (sc->codec.volume_available ? SOUND_MASK_VOLUME : 0));
	mix_setrecdevs(m, SOUND_MASK_MIC);
	if (sof_hda_codec_get_volume(sc, &left, &right) == 0)
		SOF_DBG(sc, "codec DAC master gain readback: %u:%u\n",
		    left, right);
	return (0);
}

static int
sof_mixer_set(struct snd_mixer *m, unsigned dev, unsigned left, unsigned right)
{
	struct sof_softc *sc = mix_getdevinfo(m);
	unsigned actual_left, actual_right;
	int err;

	if (dev == SOUND_MIXER_MIC || dev == SOUND_MIXER_RECLEV) {
		left = MIN(left, 100U);
		right = MIN(right, 100U);
		mtx_lock(&sc->mtx);
		if (sc->suspended || sc->quiescing) {
			sc->saved_mic_left = left;
			sc->saved_mic_right = right;
			mtx_unlock(&sc->mtx);
			return (left | (right << 8));
		}
		sc->active_ops++;
		mtx_unlock(&sc->mtx);
		err = sof_ipc_set_dmic_gain(sc, left, right);
		if (err == 0)
			sof_hda_codec_set_mic_gain(sc, left, right);
		if (err == 0) {
			mtx_lock(&sc->mtx);
			sc->saved_mic_left = left;
			sc->saved_mic_right = right;
			mtx_unlock(&sc->mtx);
		}
		sof_pcm_op_exit(sc);
		return (err == 0 ? (int)(left | (right << 8)) : -1);
	}
	if (!sof_pcm_op_enter(sc))
		return (-1);
	if (dev == SOUND_MIXER_VOLUME) {
		if (sof_hda_codec_set_volume(sc, left, right, &actual_left,
		    &actual_right) != 0) {
			sof_pcm_op_exit(sc);
			return (-1);
		}
		mtx_lock(&sc->mtx);
		sc->saved_vol_left = left;
		sc->saved_vol_right = right;
		mtx_unlock(&sc->mtx);
		SOF_TRACE(sc, "codec DAC master gain readback: %u:%u\n",
		    actual_left, actual_right);
		sof_pcm_op_exit(sc);
		return (actual_left | (actual_right << 8));
	}
	sof_pcm_op_exit(sc);
	return (left | (right << 8));
}

static uint32_t
sof_mixer_setrecsrc(struct snd_mixer *m, uint32_t src)
{
	return (SOUND_MASK_MIC);
}

static kobj_method_t sof_mixer_methods[] = {
	KOBJMETHOD(mixer_init,		sof_mixer_init),
	KOBJMETHOD(mixer_set,		sof_mixer_set),
	KOBJMETHOD(mixer_setrecsrc,	sof_mixer_setrecsrc),
	KOBJMETHOD_END
};
MIXER_DECLARE(sof_mixer);

int
sof_pcm_attach(struct sof_softc *sc)
{
	char status[SND_STATUSLEN];

	if (!sc->dmic_pipe_ready || !sc->dmic_streaming)
		return (ENXIO);

#if __FreeBSD_version >= 1500027
	pcm_init(sc->dev, sc);
#endif
	pcm_setflags(sc->dev,
	    pcm_getflags(sc->dev) | SD_F_MPSAFE | SD_F_SOFTPCMVOL);
	mixer_init(sc->dev, &sof_mixer_class, sc);

#if __FreeBSD_version < 1500027
	if (pcm_register(sc->dev, sc,
	    (sc->play_pipe_ready && sof_dsp_playback_buffer(sc) != NULL) ? 1 : 0,
	    1) != 0) {
		device_printf(sc->dev, "pcm_register failed\n");
		return (ENXIO);
	}
#endif

	if (sc->play_pipe_ready && sof_dsp_playback_buffer(sc) != NULL &&
	    pcm_addchan(sc->dev, PCMDIR_PLAY, &sof_chan_class, sc) != 0)
		device_printf(sc->dev, "playback channel initialization failed\n");
	pcm_addchan(sc->dev, PCMDIR_REC, &sof_chan_class, sc);

	snprintf(status, sizeof(status), "on %s (%s)",
	    device_get_nameunit(device_get_parent(sc->dev)),
	    sc->play_pipe_ready && sof_dsp_playback_buffer(sc) != NULL ?
	    "Intel SOF Audio" : "Intel SOF DMIC Capture");
#if __FreeBSD_version >= 1500027
	if (pcm_register(sc->dev, status) != 0) {
		device_printf(sc->dev, "pcm_register failed\n");
		(void)pcm_unregister(sc->dev);
		return (ENXIO);
	}
#else
	pcm_setstatus(sc->dev, status);
#endif

	sc->pcm_registered = true;
	return (0);
}

int
sof_pcm_detach(struct sof_softc *sc)
{
	if (!sc->pcm_registered)
		return (0);

	if (pcm_unregister(sc->dev) != 0)
		return (EBUSY);

	sc->pcm_registered = false;
	return (0);
}
