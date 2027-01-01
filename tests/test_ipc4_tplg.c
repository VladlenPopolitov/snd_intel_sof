/*
 * Userland checks for the IPC4 topology and module table parsers.
 * Usage: test_ipc4_tplg [topology.tplg]
 * The firmware module table is synthesized from the UUIDs used by the graph.
 */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../sof_ipc4.h"

static const uint8_t uuids[][16] = {
	{ 0x83, 0x0c, 0xa0, 0x9b, 0x12, 0xca, 0x83, 0x4a,
	  0x94, 0x3c, 0x1f, 0xa2, 0xe8, 0x2f, 0x9d, 0xda },	/* copier */
	{ 0xb2, 0x6e, 0x65, 0x39, 0x71, 0x3b, 0x49, 0x40,
	  0x8d, 0x3f, 0xf9, 0x2c, 0xd5, 0xc4, 0x3c, 0x09 },	/* mixin */
	{ 0x5a, 0x50, 0x56, 0x3c, 0xd7, 0x24, 0x8f, 0x41,
	  0xbd, 0xdc, 0xc1, 0xf5, 0xa3, 0xac, 0x2a, 0xe0 },	/* mixout */
	{ 0xa8, 0xa9, 0xbc, 0x61, 0xd0, 0x18, 0x18, 0x4a,
	  0x8e, 0x7b, 0x26, 0x39, 0x21, 0x98, 0x04, 0xb7 },	/* gain */
};
#define NUUIDS	(sizeof(uuids) / sizeof(uuids[0]))

static struct sof_ipc4_tplg tplg;

static const struct {
	const char *name;
	unsigned pipeline, param_id, size;
} expected_configs[] = {
	{ "eqiir.2.1", 2, 0, 88 },
	{ "eqfir.2.1", 2, 0, 56 },
	{ "drc.2.1", 2, 0, 108 },
	{ "eqiir.4.1", 4, 0, 88 },
	{ "tdfb.11.1", 11, 0, 788 },
	{ "drc.11.1", 11, 0, 108 },
	{ "eqiir.12.1", 12, 0, 88 },
};

static uint32_t
word(const uint8_t *p)
{
	return (sof_ipc4_read_le32(p));
}

static void
put_word(uint8_t *p, uint32_t value)
{
	p[0] = (uint8_t)value;
	p[1] = (uint8_t)(value >> 8);
	p[2] = (uint8_t)(value >> 16);
	p[3] = (uint8_t)(value >> 24);
}

static void
test_gateway_config(void)
{
	struct sof_ipc4_module module;
	uint8_t blob[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
	uint8_t large_blob[4016] = { 0 };

	memset(&module, 0, sizeof(module));
	module.kind = SOF_IPC4_COPIER_DAI;
	module.param_bytes = SOF_IPC4_COPIER_CFG_SIZE;
	module.param[68] = 7;
	module.param[72] = 42;
	assert(sof_ipc4_copier_set_gateway_config(&module, blob, sizeof(blob)) == 0);
	assert(module.init_extra_bytes == 88);
	assert(word(module.init_extra + 68) == 7);
	assert(word(module.init_extra + 72) == 42);
	assert(word(module.init_extra + 76) == 2);
	assert(memcmp(module.init_extra + 80, blob, sizeof(blob)) == 0);
	assert(sof_ipc4_copier_set_gateway_config(&module, blob, 7) == EINVAL);
	assert(sof_ipc4_copier_set_gateway_config(&module, blob, 0) == EINVAL);
	assert(sof_ipc4_copier_set_gateway_config(&module, blob,
	    sizeof(module.init_extra)) == EINVAL);
	assert(sof_ipc4_copier_set_gateway_config(&module, large_blob,
	    sizeof(large_blob)) == 0);
	assert(module.init_extra_bytes == 4096);
	assert(word(module.init_extra + 76) == sizeof(large_blob) / 4);
	module.kind = SOF_IPC4_GAIN;
	assert(sof_ipc4_copier_set_gateway_config(&module, blob, sizeof(blob)) == EINVAL);
}

static void
test_module_table(void)
{
	uint8_t reply[4 + 2 * SOF_IPC4_MODULE_ENTRY_SIZE];
	struct sof_ipc4_fw_module modules[2];
	unsigned count;

	memset(reply, 0, sizeof(reply));
	reply[0] = 2;
	reply[4 + SOF_IPC4_MODULE_ENTRY_SIZE] = 1;
	memcpy(reply + 4 + SOF_IPC4_MODULE_ENTRY_SIZE + 4, "COPIER", 6);
	memcpy(reply + 4 + SOF_IPC4_MODULE_ENTRY_SIZE + 12, uuids[0], 16);
	assert(sof_ipc4_parse_modules(reply, sizeof(reply), modules, 2,
	    &count) == 0);
	assert(count == 2 && modules[1].module_id == 1);
	assert(strcmp(modules[1].name, "COPIER") == 0);
	assert(memcmp(modules[1].uuid, uuids[0], 16) == 0);
	/* Duplicate runtime IDs are rejected. */
	reply[4 + SOF_IPC4_MODULE_ENTRY_SIZE] = 0;
	assert(sof_ipc4_parse_modules(reply, sizeof(reply), modules, 2,
	    &count) == EINVAL);
	/* Untouched manifest entries take their table index. */
	memcpy(reply + 4, "$AME", 4);
	memcpy(reply + 4 + SOF_IPC4_MODULE_ENTRY_SIZE, "$AME", 4);
	assert(sof_ipc4_parse_modules(reply, sizeof(reply), modules, 2,
	    &count) == 0);
	assert(modules[0].module_id == 0 && modules[1].module_id == 1);
}

static struct sof_ipc4_module *
find(const char *name)
{
	unsigned i;

	for (i = 0; i < tplg.module_count; i++)
		if (strcmp(tplg.modules[i].name, name) == 0)
			return (&tplg.modules[i]);
	fprintf(stderr, "missing module %s\n", name);
	exit(1);
}

static int
bound(const char *src, const char *dst)
{
	unsigned i;

	for (i = 0; i < tplg.binding_count; i++)
		if (&tplg.modules[tplg.bindings[i].src] == find(src) &&
		    &tplg.modules[tplg.bindings[i].dst] == find(dst))
			return (1);
	return (0);
}

static void
test_order_synthetic(void)
{
	uint8_t selected[SOF_IPC4_MAX_MODULES] = { 1, 1, 1, 1, 0 };
	uint8_t order[SOF_IPC4_MAX_BINDINGS];
	unsigned count, position[4], i;

	memset(&tplg, 0, sizeof(tplg));
	tplg.module_count = 5;
	tplg.binding_count = 5;
	tplg.bindings[0] = (struct sof_ipc4_binding){ .src = 2, .dst = 3,
	    .src_queue = 1, .dst_queue = 1 };
	tplg.bindings[1] = (struct sof_ipc4_binding){ .src = 0, .dst = 2,
	    .src_queue = 1 };
	tplg.bindings[2] = (struct sof_ipc4_binding){ .src = 1, .dst = 3 };
	tplg.bindings[3] = (struct sof_ipc4_binding){ .src = 0, .dst = 1 };
	tplg.bindings[4] = (struct sof_ipc4_binding){ .src = 4, .dst = 3 };
	assert(sof_ipc4_order_bindings(&tplg, selected, order, &count) == 0);
	assert(count == 4);
	for (i = 0; i < count; i++) {
		assert(order[i] < 4);
		position[order[i]] = i;
	}
	assert(position[1] < position[0]);
	assert(position[3] < position[2]);
	assert(tplg.bindings[0].src_queue == 1 && tplg.bindings[0].dst_queue == 1);
	tplg.bindings[4] = (struct sof_ipc4_binding){ .src = 3, .dst = 0 };
	assert(sof_ipc4_order_bindings(&tplg, selected, order, &count) == EINVAL);
	tplg.bindings[4].dst = 5;
	assert(sof_ipc4_order_bindings(&tplg, selected, order, &count) == EINVAL);
}

static void
test_bind_order(int capture)
{
	uint8_t selected[SOF_IPC4_MAX_MODULES] = { 0 };
	uint8_t known[SOF_IPC4_MAX_MODULES] = { 0 };
	uint8_t order[SOF_IPC4_MAX_BINDINGS];
	unsigned count, i, expected;

	for (i = 0; i < tplg.module_count; i++) {
		unsigned id = tplg.modules[i].pipeline_id;
		selected[i] = capture ? (id == 3 || id == 4 || id == 11 || id == 12) :
		    (id == 1 || id == 2);
		known[i] = selected[i] && (capture ?
		    tplg.modules[i].kind == SOF_IPC4_COPIER_DAI :
		    tplg.modules[i].kind == SOF_IPC4_COPIER_HOST);
	}
	expected = 0;
	for (i = 0; i < tplg.binding_count; i++)
		if (selected[tplg.bindings[i].src] && selected[tplg.bindings[i].dst])
			expected++;
	assert(sof_ipc4_order_bindings(&tplg, selected, order, &count) == 0);
	assert(count == expected && count != 0);
	for (i = 0; i < count; i++) {
		const struct sof_ipc4_binding *binding = &tplg.bindings[order[i]];
		assert(known[binding->src]);
		known[binding->dst] = 1;
	}
	for (i = 0; i < tplg.module_count; i++)
		if (selected[i])
			assert(known[i]);
}

/* Parse an exact-size copy so that sanitizers catch any overread. */
static int
parse_copy(const uint8_t *data, size_t size,
    const struct sof_ipc4_fw_module *fw, unsigned nfw)
{
	const char *reason;
	uint8_t *copy;
	int error;

	copy = malloc(size != 0 ? size : 1);
	assert(copy != NULL);
	memcpy(copy, data, size);
	error = sof_ipc4_tplg_parse(copy, size, fw, nfw, &tplg, &reason);
	free(copy);
	return (error);
}

static void
test_topology(const char *path)
{
	/* The process modules have more UUIDs; collect them from the file. */
	struct sof_ipc4_fw_module fw[SOF_IPC4_MAX_FW_MODULES];
	struct sof_ipc4_module *m;
	const char *reason;
	static uint8_t data[1 << 18], mutated[1 << 18];
	unsigned nfw, i, j;
	uint32_t dma_size;
	size_t size, off, header, control, widget, section, extra;
	FILE *f;

	f = fopen(path, "rb");
	assert(f != NULL);
	size = fread(data, 1, sizeof(data), f);
	assert(size > 0 && size < sizeof(data));
	fclose(f);

	memset(fw, 0, sizeof(fw));
	for (nfw = 0; nfw < NUUIDS; nfw++)
		memcpy(fw[nfw].uuid, uuids[nfw], 16);
	/* UUID tuple: array header {32, 0, 1}, token 405, 16 bytes. */
	for (off = 0; off + 32 <= size; off++) {
		if (word(data + off) != 32 || word(data + off + 4) != 0 ||
		    word(data + off + 8) != 1 || word(data + off + 12) != 405)
			continue;
		for (i = 0; i < nfw; i++)
			if (memcmp(fw[i].uuid, data + off + 16, 16) == 0)
				break;
		if (i == nfw) {
			assert(nfw < SOF_IPC4_MAX_FW_MODULES);
			memcpy(fw[nfw++].uuid, data + off + 16, 16);
		}
	}
	for (i = 0; i < nfw; i++)
		fw[i].module_id = (uint16_t)(i + 1);

	if (sof_ipc4_tplg_parse(data, size, fw, nfw, &tplg, &reason) != 0) {
		fprintf(stderr, "parse failed: %s\n", reason);
		exit(1);
	}
	printf("%u pipelines, %u modules, %u bindings, %u skipped routes\n",
	    tplg.pipeline_count, tplg.module_count, tplg.binding_count,
	    tplg.skipped_routes);
	j = 0;
	for (i = 0; i < tplg.module_count; i++) {
		unsigned k;
		m = &tplg.modules[i];
		for (k = 0; k < m->config_count; k++) {
			const struct sof_ipc4_module_config *config = &m->configs[k];
			struct sof_ipc4_request request;
			unsigned expected;
			printf("%s pipeline=%u param_id=%u size=%u\n", m->name,
			    m->pipeline_id, config->param_id, config->size);
			for (expected = 0; expected < sizeof(expected_configs) /
			    sizeof(expected_configs[0]); expected++)
				if (strcmp(m->name, expected_configs[expected].name) == 0)
					break;
			assert(expected < sizeof(expected_configs) /
			    sizeof(expected_configs[0]));
			assert(m->config_count == 1);
			assert(m->pipeline_id == expected_configs[expected].pipeline);
			assert(config->param_id == expected_configs[expected].param_id);
			assert(config->size == expected_configs[expected].size);
			assert(config->data >= data && config->data <= data + size);
			assert(config->size <= (size_t)(data + size - config->data));
			assert(m->kind == SOF_IPC4_PROCESS);
			assert(m->param_bytes == SOF_IPC4_BASE_CFG_SIZE);
			assert(word(m->param) == m->cpc);
			assert(word(m->param + 4) == m->in.buffer_size);
			assert(word(m->param + 8) == m->out.buffer_size);
			assert(word(m->param + 16) == m->in.rate);
			assert(sof_ipc4_module_config_request(m, config, &request) == 0);
			assert((request.extension & 0xfffffU) == config->size);
			assert(((request.extension >> 20) & 0xffU) == config->param_id);
			assert((request.extension & 0x30000000U) == 0x30000000U);
			j++;
		}
	}
	assert(j == sizeof(expected_configs) / sizeof(expected_configs[0]));
	m = find("tdfb.11.1");
	assert(m->init_extra_bytes == 120 && m->in_pins == 1 && m->out_pins == 1);
	assert(word(m->init_extra + 40) == 0x10001);
	assert(word(m->init_extra + 56) == m->in.pin_index);
	assert(word(m->init_extra + 60) == m->in.buffer_size);
	assert(word(m->init_extra + 64) == m->in.rate);
	assert(word(m->init_extra + 84) == m->in.fmt_cfg);
	assert(word(m->init_extra + 88) == m->out.pin_index);
	assert(word(m->init_extra + 92) == m->out.buffer_size);
	assert(word(m->init_extra + 96) == m->out.rate);
	assert(word(m->init_extra + 116) == m->out.fmt_cfg);
	for (i = 0; i < sizeof(expected_configs) / sizeof(expected_configs[0]); i++)
		assert(find(expected_configs[i].name)->config_count == 1);
	header = (size_t)(find("eqiir.2.1")->configs[0].data - data) - 32;
	control = header - 240;
	extra = 240 + 32 + 88;
	for (section = 0; section < control; section += 36 + word(data + section + 24))
		if (control < section + 36 + word(data + section + 24))
			break;
	assert(section < control && word(data + section + 12) == 5);
	for (widget = section + 36; widget < control; widget++)
		if (word(data + widget) == 132 &&
		    memcmp(data + widget + 8, "eqiir.2.1", sizeof("eqiir.2.1")) == 0)
			break;
	assert(widget < control && word(data + widget + 124) == 1);
	memcpy(mutated, data, size);
	put_word(mutated + header, 0);
	assert(parse_copy(mutated, size, fw, nfw) == EINVAL);
	memcpy(mutated, data, size);
	put_word(mutated + header + 8, 89);
	assert(parse_copy(mutated, size, fw, nfw) == EINVAL);
	memcpy(mutated, data, size);
	put_word(mutated + header + 4, 256);
	assert(parse_copy(mutated, size, fw, nfw) == EINVAL);
	memcpy(mutated, data, size);
	put_word(mutated + control + 236, 31);
	assert(parse_copy(mutated, size, fw, nfw) == EINVAL);
	assert(size + extra < sizeof(mutated));
	memcpy(mutated, data, control + extra);
	memcpy(mutated + control + extra, data + control, extra);
	memcpy(mutated + control + 2 * extra, data + control + extra,
	    size - control - extra);
	put_word(mutated + section + 24, word(data + section + 24) + extra);
	put_word(mutated + widget + 124, 2);
	put_word(mutated + header + extra + 4, 7);
	assert(sof_ipc4_tplg_parse(mutated, size + extra, fw, nfw, &tplg,
	    &reason) == 0);
	m = find("eqiir.2.1");
	assert(m->config_count == 2 && m->configs[0].param_id == 0 &&
	    m->configs[1].param_id == 7 && m->configs[1].size == 88 &&
	    m->configs[1].data == mutated + header + extra + 32);
	assert(size + SOF_IPC4_MAX_CONFIGS * extra < sizeof(mutated));
	memcpy(mutated, data, control);
	for (i = 0; i <= SOF_IPC4_MAX_CONFIGS; i++)
		memcpy(mutated + control + i * extra, data + control, extra);
	memcpy(mutated + control + (SOF_IPC4_MAX_CONFIGS + 1) * extra,
	    data + control + extra, size - control - extra);
	put_word(mutated + section + 24, word(data + section + 24) +
	    SOF_IPC4_MAX_CONFIGS * extra);
	put_word(mutated + widget + 124, SOF_IPC4_MAX_CONFIGS + 1);
	assert(parse_copy(mutated, size + SOF_IPC4_MAX_CONFIGS * extra,
	    fw, nfw) == EINVAL);
	memmove(mutated + control + SOF_IPC4_MAX_CONFIGS * extra,
	    mutated + control + (SOF_IPC4_MAX_CONFIGS + 1) * extra,
	    size - control - extra);
	put_word(mutated + section + 24, word(data + section + 24) +
	    (SOF_IPC4_MAX_CONFIGS - 1) * extra);
	put_word(mutated + widget + 124, SOF_IPC4_MAX_CONFIGS);
	assert(sof_ipc4_tplg_parse(mutated,
	    size + (SOF_IPC4_MAX_CONFIGS - 1) * extra, fw, nfw, &tplg,
	    &reason) == 0);
	assert(find("eqiir.2.1")->config_count == SOF_IPC4_MAX_CONFIGS);
	assert(sof_ipc4_tplg_parse(data, size, fw, nfw, &tplg, &reason) == 0);
	assert(bound("host-copier.0.playback", "gain.1.1"));
	assert(bound("gain.1.1", "mixin.1.1"));
	assert(bound("mixin.1.1", "mixout.2.1"));
	assert(bound("drc.2.1", "dai-copier.HDA.Analog.playback"));
	assert(bound("gain.2.1", "eqiir.2.1"));
	assert(bound("eqiir.2.1", "eqfir.2.1"));
	assert(bound("eqfir.2.1", "drc.2.1"));
	assert(bound("dai-copier.DMIC.dmic01.capture", "gain.12.1"));
	assert(bound("gain.12.1", "eqiir.12.1"));
	assert(bound("eqiir.12.1", "module-copier.12.2"));
	assert(bound("module-copier.12.2", "tdfb.11.1"));
	assert(bound("tdfb.11.1", "drc.11.1"));
	assert(bound("dai-copier.HDA.Analog.capture", "eqiir.4.1"));
	assert(bound("eqiir.4.1", "module-copier.4.2"));
	assert(bound("module-copier.4.2", "host-copier.0.capture"));
	assert(bound("drc.11.1", "host-copier.6.capture"));
	test_bind_order(0);
	test_bind_order(1);

	m = find("dai-copier.HDA.Analog.playback");
	assert(m->kind == SOF_IPC4_COPIER_DAI && m->pipeline_id == 2);
	assert(m->param_bytes == SOF_IPC4_COPIER_CFG_SIZE);
	assert(word(m->param + 68) == 0x800);
	dma_size = word(m->param + 72);
	assert(dma_size > 0);
	assert(sof_ipc4_copier_set_dma_index(m, 1) == 0);
	assert(word(m->param + 68) == 0x801);
	assert(word(m->param + 72) == dma_size);
	assert(sof_ipc4_copier_set_gateway_node(m, 2,
	    ipc4_hda_link_input_class) == 0);
	assert(word(m->param + 68) == 0x902);
	assert(sof_ipc4_copier_set_gateway_node(m, 0,
	    ipc4_dmic_link_input_class) == 0);
	assert(word(m->param + 68) == 0xb00);
	assert(sof_ipc4_copier_set_dma_index(m, 256) == EINVAL);
	assert(sof_ipc4_copier_set_dma_index(find("module-copier.4.2"), 0) ==
	    EINVAL);
	assert(word(find("dai-copier.DMIC.dmic01.capture")->param +
	    SOF_IPC4_COPIER_NODE_ID_OFFSET) == 0xb00);
	m = find("dai-copier.DMIC.dmic01.capture");
	assert(m->kind == SOF_IPC4_COPIER_DAI && m->pipeline_id == 12);
	assert(sof_ipc4_copier_set_gateway_node(m, 0,
	    ipc4_dmic_link_input_class) == 0);
	assert(word(m->param + 68) == 0x0b00);
	m = find("host-copier.6.capture");
	assert(m->kind == SOF_IPC4_COPIER_HOST && m->pipeline_id == 11);
	assert(sof_ipc4_copier_set_gateway_node(m, 0,
	    ipc4_hda_host_input_class) == 0);
	assert(word(m->param + 68) == 0x0100);
	m = find("dai-copier.HDA.Analog.capture");
	assert(m->kind == SOF_IPC4_COPIER_DAI && m->pipeline_id == 4);
	assert(sof_ipc4_copier_set_gateway_node(m, 2,
	    ipc4_hda_link_input_class) == 0);
	assert(word(m->param + 68) == 0x0902);
	m = find("host-copier.0.capture");
	assert(m->kind == SOF_IPC4_COPIER_HOST && m->pipeline_id == 3);
	assert(sof_ipc4_copier_set_gateway_node(m, 1,
	    ipc4_hda_host_input_class) == 0);
	assert(word(m->param + 68) == 0x0101);
	assert(find("gain.2.1")->param_bytes == 64);
	for (i = 0; i < tplg.module_count; i++)
		for (j = i + 1; j < tplg.module_count; j++)
			assert(tplg.modules[i].module_id !=
			    tplg.modules[j].module_id ||
			    tplg.modules[i].instance_id !=
			    tplg.modules[j].instance_id);

	assert(parse_copy(data, size, fw, 1) != 0);
	for (off = 0; off < size; off += off < 4096 ? 1 : 37)
		(void)parse_copy(data, off, fw, nfw);
	assert(parse_copy(data, size - 1, fw, nfw) != 0);
	memcpy(mutated, data, size);
	for (off = 0; off + 4 <= size; off += 13) {
		memset(mutated + off, 0xff, 4);
		(void)parse_copy(mutated, size, fw, nfw);
		memcpy(mutated + off, data + off, 4);
	}
}

int
main(int argc, char **argv)
{
	test_gateway_config();
	test_module_table();
	test_order_synthetic();
	if (argc > 1)
		test_topology(argv[1]);
	return (0);
}
