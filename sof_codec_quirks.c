#include "sof.h"

static int
sof_quirk_node_verb(struct sof_softc *sc, uint8_t node, uint8_t verb,
    uint16_t payload, uint32_t *response)
{
	return (sof_hda_codec_verb(sc, sc->codec.mic_codec, node,
	    ((uint16_t)verb << 8) | (payload >> 8), payload & 0xff, response));
}

static int
sof_quirk_verb(struct sof_softc *sc, uint8_t verb, uint16_t payload,
    uint32_t *response)
{
	return (sof_quirk_node_verb(sc, 0x20, verb, payload, response));
}

static void
sof_alc255_trace_capture(struct sof_softc *sc)
{
	static const uint8_t nodes[] = { 0x19, 0x1a, 0x08 };
	uint32_t value;
	unsigned int index, channel;

	if (sof_debug < 2)
		return;
	for (index = 0; index < nitems(nodes); index++) {
		if (nodes[index] != 0x08 &&
		    sof_hda_codec_verb(sc, sc->codec.mic_codec, nodes[index],
		    0xf07, 0, &value) == 0)
			SOF_TRACE(sc, "ALC255 pin 0x%02x control=0x%02x\n",
			    nodes[index], value & 0xff);
		for (channel = 0; channel < 2; channel++) {
			if (sof_quirk_node_verb(sc, nodes[index], 0xb,
			    channel == 0 ? 0x2000 : 0, &value) == 0)
				SOF_TRACE(sc, "ALC255 input 0x%02x channel=%u readback=0x%02x\n",
				    nodes[index], channel, value & 0xff);
		}
	}
	for (index = 0; index < 6; index++) {
		for (channel = 0; channel < 2; channel++) {
			if (sof_quirk_node_verb(sc, 0x23, 0xb,
			    (channel == 0 ? 0x2000 : 0) | index, &value) == 0)
				SOF_TRACE(sc, "ALC255 mixer 0x23 input=%u channel=%u readback=0x%02x\n",
				    index, channel, value & 0xff);
		}
	}
}

static int
sof_alc255_fujitsu(struct sof_softc *sc, enum sof_codec_quirk_stage stage,
    bool plugged)
{
	uint32_t value;
	unsigned int gain;
	int error;

	if (stage == SOF_CODEC_QUIRK_JACK_UPDATE) {
		error = sof_quirk_verb(sc, 5, 0x45, &value);
		if (error == 0)
			error = sof_quirk_verb(sc, 4, plugged ? 0xd089 : 0x5089, &value);
		value = 0;
		if (error == 0 && plugged) {
			DELAY(20000);
			error = sof_quirk_verb(sc, 5, 0x46, &value);
			if (error == 0)
				error = sof_quirk_verb(sc, 0xc, 0, &value);
		}
		if (error == 0) {
			sc->codec.mic_coefficient = value;
			sc->codec.mic_auto_detected = plugged &&
			    (((value & 0x30) == 0x30) || (value & 0x04) != 0);
			SOF_INFO(sc, "ALC255 jack coefficient 0x46=0x%04x\n", value & 0xffff);
		}
		if (error == 0 && plugged) {
			error = sof_hda_codec_verb(sc, sc->codec.mic_codec, 0x1a,
			    0xf00, 0x0d, &value);
			if (error != 0)
				return (error);
			gain = MIN(1U, (value >> 8) & 0x7f);
			error = sof_hda_codec_verb(sc, sc->codec.mic_codec, 0x1a,
			    0x707, 0x24, &value);
			if (error == 0)
				error = sof_quirk_node_verb(sc, 0x1a, 3, 0x7000 | gain, &value);
			if (error == 0)
				error = sof_quirk_node_verb(sc, 0x23, 3, 0x7180, &value);
			if (error == 0)
				error = sof_quirk_node_verb(sc, 0x23, 3, 0x7200, &value);
			if (error == 0) {
				sc->codec.mic_pin = 0x1a;
				SOF_INFO(sc, "ALC255 headset: pin 0x1a amp step=%u, mixer input 2\n", gain);
				sof_alc255_trace_capture(sc);
			}
		}
		return (error);
	}
	error = sof_quirk_verb(sc, 5, 0x46, &value);
	if (error == 0)
		error = sof_quirk_verb(sc, 0xc, 0, &value);
	if (error == 0)
		error = sof_quirk_verb(sc, 4, (value & 0xffffU) | 0x3000U, &value);
	if (error == 0)
		error = sof_quirk_verb(sc, 5, 0x46, &value);
	if (error == 0)
		error = sof_quirk_verb(sc, 0xc, 0, &value);
	if (error == 0)
		SOF_INFO(sc, "ALC255 quirk COEF 0x46 readback=0x%04x\n", value & 0xffff);
	return (error);
}

static const struct sof_codec_quirk sof_codec_quirk_table[] = {
	{ 0x10ec0255, 0x1e26711a, "Fujitsu ALC255", sof_alc255_fujitsu },
};

int
sof_codec_quirk_run(struct sof_softc *sc, enum sof_codec_quirk_stage stage,
    bool plugged)
{
	size_t index;

	if (!sof_codec_quirks)
		return (0);
	for (index = 0; index < nitems(sof_codec_quirk_table); index++) {
		const struct sof_codec_quirk *quirk = &sof_codec_quirk_table[index];
		if (quirk->codec_id == sc->codec.mic_codec_id &&
		    quirk->subsys_id == sc->codec.mic_subsys_id) {
			if (stage != SOF_CODEC_QUIRK_JACK_UPDATE)
				device_printf(sc->dev, "codec quirk matched: %s\n", quirk->name);
			return (quirk->apply(sc, stage, plugged));
		}
	}
	return (0);
}