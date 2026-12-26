/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

/* UTF-8 labels and the translations of qsTr(). */
#include <assert.h>
#include <errno.h>
#include <string.h>

#include "eqml_input.h"

/* In the order of source, context and disambiguation. */
static const struct eqml_message messages[] = {
	{ "Main", "Off", NULL }, { "Main", "Off", "lamp" },
	{ "Other", "Off", NULL }, { "Main", "Start", NULL }
};
static const char *const russian[] = { "Нет", "Погашена", NULL, "Старт" };
static const char *const wrong[] = { "a\tb", "a\tb", "a\tb", "a\tb" };
static const struct eqml_language languages[] = { { "ru", russian },
	{ "xx", wrong } };
static const struct eqml_translations translations = {
	messages, 4, languages, 2
};

static const struct eqml_node nodes[] = {
	{ .kind = EQML_NODE_RECT, .parent = -1, .width = 100, .height = 60,
	    .text_slot = -1, .opacity_area = -1, .drag_target = -1 },
	{ .kind = EQML_NODE_TEXT, .text = "Start", .context = "Main",
	    .pixel_size = 14, .text_slot = -1, .opacity_area = -1 },
	{ .kind = EQML_NODE_TEXT, .text = "Off", .context = "Main",
	    .disambiguation = "lamp", .pixel_size = 14, .text_slot = 0,
	    .opacity_area = -1 }
};
static const struct eqml_program program = {
	.nodes = nodes, .node_count = 3, .string_count = 1
};
static const struct eqml_scene scene = {
	.width = 100, .height = 60, .program = &program
};

static uint16_t pixels[60][100];

static int
write_row(void *cookie, uint16_t y, const uint16_t *row, uint16_t width)
{
	(void)cookie;
	memcpy(pixels[y], row, width * sizeof(*row));
	return 0;
}

static void
test_static(void)
{
	/* The size 8 shows the bitmap as it is. */
	static const struct eqml_item items[] = { { .kind = EQML_TEXT,
	    .data.text = { .prefix = "Off", .context = "Main", .binding = -1,
	    .color = 0xffff, .pixel_size = 8 } } };
	static const struct eqml_scene labels = { .width = 100, .height = 60,
	    .items = items, .item_count = 1 };
	static const struct eqml_text pair[] = {
		{ .prefix = "x…", .binding = -1, .pixel_size = 8 },
		{ .prefix = "♸ ", .binding = -1, .pixel_size = 8 } };
	uint16_t line[100];
	struct eqml_text_shape shape, other;

	assert(eqml_text_shape(&labels, NULL, &pair[0], &shape) == 0);
	assert(eqml_text_shape(&labels, NULL, &pair[1], &other) == 0);
	assert(shape.key != other.key);
	assert(eqml_set_language(&translations, "xx") == 0);
	assert(eqml_render(&labels, NULL, line, 100, write_row, NULL) == 0);

	assert(eqml_set_language(&translations, "ru") == 0);
	assert(eqml_text_shape(&labels, NULL, &items[0].data.text, &shape) == 0);
	assert(shape.width == 3 * 9 - 1);
	assert(eqml_render(&labels, NULL, line, 100, write_row, NULL) == 0);
	/* The third letter is a Cyrillic one that looks like T. */
	assert(pixels[2][18] == 0xffff && pixels[2][23] == 0xffff);
	assert(pixels[4][18] == 0 && pixels[4][20] == 0xffff);
}

int
main(void)
{
	char text[EQML_STRING_CAP];
	struct eqml_ui *ui;
	uint32_t code;

	assert(eqml_next_letter("я", &code) == 2 && code == 0x44f);
	assert(eqml_next_letter("€", &code) == 3 && code == 0x20ac);
	assert(eqml_next_letter("\xc0\x80", &code) == 0);
	assert(eqml_next_letter("\xc0\x8a", &code) == 0);
	assert(eqml_next_letter("\xd1", &code) == 0);
	assert(eqml_next_letter("\xed\xa0\x80", &code) == 0);
	assert(eqml_next_letter("\n", &code) == 1 && code == 10);
	assert(eqml_next_letter("\t", &code) == 0);
	assert(eqml_string_copy(text, "Привет") == 0);
	assert(eqml_string_copy(text, "\xff") == -1 && errno == EILSEQ);
	memset(text, 'a', sizeof(text));
	memcpy(text + 254, "я", 2);
	assert(eqml_string_copy(text, text) == -1);

	assert(strcmp(eqml_translate("Main", "Off", NULL), "Off") == 0);
	assert(eqml_set_language(&translations, "de") == -1 && errno == ENOENT);
	assert(eqml_set_language(&translations, "ru") == 0);
	assert(strcmp(eqml_translate("Main", "Off", NULL), "Нет") == 0);
	assert(strcmp(eqml_translate("Main", "Off", ""), "Нет") == 0);
	assert(strcmp(eqml_translate("Main", "Off", "lamp"), "Погашена") == 0);
	assert(strcmp(eqml_translate("Main", "Off", "door"), "Нет") == 0);
	assert(strcmp(eqml_translate("Other", "Off", NULL), "Off") == 0);
	assert(strcmp(eqml_translate("Main", "None", NULL), "None") == 0);

	/* A UI starts in the language, and can change it later. */
	ui = eqml_ui_create(&scene, NULL, NULL);
	assert(ui != NULL);
	assert(strcmp(eqml_ui_string(ui, 0), "Погашена") == 0);
	assert(strcmp(eqml_ui_frame(ui)->items[1].data.text.prefix, "Старт") == 0);
	assert(eqml_set_language(NULL, NULL) == 0);
	assert(eqml_ui_retranslate(ui) == 0);
	assert(strcmp(eqml_ui_string(ui, 0), "Off") == 0);
	assert(strcmp(eqml_ui_frame(ui)->items[1].data.text.prefix, "Start") == 0);
	/* A label cannot have a tab, so the source stays. */
	assert(eqml_set_language(&translations, "xx") == 0);
	assert(eqml_ui_retranslate(ui) == 0);
	assert(strcmp(eqml_ui_string(ui, 0), "Off") == 0);
	assert(strcmp(eqml_ui_frame(ui)->items[1].data.text.prefix, "Start") == 0);
	/* An assigned text stays, also if it was equal. */
	assert(eqml_ui_set(ui, 0, "Off") == 0);
	assert(eqml_set_language(&translations, "ru") == 0);
	assert(eqml_ui_retranslate(ui) == 0);
	assert(strcmp(eqml_ui_string(ui, 0), "Off") == 0);
	eqml_ui_destroy(ui);

	test_static();
	return 0;
}
