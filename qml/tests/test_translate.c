/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

/* UTF-8 labels and the translations of qsTr(). */
#include <assert.h>
#include <errno.h>
#include <string.h>

#include "eqml_input.h"

/* In the order of source, context and disambiguation. */
static const struct eqml_message messages[] = {
	{ "Main", "%n files", NULL, 0 }, { "Main", "%n keys", NULL, 1 },
	{ "Main", "Off", NULL, 0 }, { "Main", "Off", "lamp", 0 },
	{ "Other", "Off", NULL, 0 }, { "Main", "Start", NULL, 0 }
};
static const char *const russian[] = { "%n ф.",
	"%n ключ\0%n ключа\0%n ключей, да, %n", "Нет", "Погашена", NULL, "Старт" };
static const char *const wrong[] = { "a\tb", "a\tb", "a\tb", "a\tb", "a\tb", "a\tb" };

static unsigned int
russian_form(uint32_t n)
{
	return n % 10 == 1 && n % 100 != 11 ? 0 : n % 10 >= 2 &&
	    n % 10 <= 4 && (n % 100 < 10 || n % 100 >= 20) ? 1 : 2;
}

static const struct eqml_language languages[] = {
	{ "ru", russian, russian_form }, { "xx", wrong, NULL } };
static const struct eqml_translations translations = {
	messages, 6, languages, 2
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

static void
test_count(void)
{
	static const struct { int32_t n; const char *text; } want[] = {
		{ 1, "1 ключ" }, { 3, "3 ключа" }, { 11, "11 ключей, да, 11" },
		{ -22, "-22 ключа" }, { INT32_MIN, "-2147483648 ключей, да, "
		    "-2147483648" }
	};
	char text[64];

	for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
		assert(eqml_translate_count(text, sizeof(text), "Main",
		    "%n keys", NULL, want[i].n) == 0);
		assert(strcmp(text, want[i].text) == 0);
	}
	/* This one has no forms. */
	assert(eqml_translate_count(text, sizeof(text), "Main", "%n files",
	    "unknown", 5) == 0 && strcmp(text, "5 ф.") == 0);
	assert(eqml_translate_count(text, 8, "Main", "%n keys", NULL,
	    1) == -1 && errno == E2BIG);
	assert(eqml_translate_count(text, sizeof(text), "Main", "50% %n%",
	    NULL, 7) == 0 && strcmp(text, "50% 7%") == 0);
	assert(strcmp(eqml_language(), "ru") == 0);
	assert(eqml_set_language(&translations, NULL) == 0);
	assert(eqml_translate_count(text, sizeof(text), "Main", "%n keys",
	    NULL, 3) == 0 && strcmp(text, "3 keys") == 0);
	/* As Qt.uiLanguage: one without translations shows the sources. */
	eqml_select_language("ru");
	assert(strcmp(eqml_translate("Main", "Off", NULL), "Нет") == 0);
	eqml_select_language("de");
	assert(strcmp(eqml_language(), "de") == 0);
	assert(strcmp(eqml_translate("Main", "Off", NULL), "Off") == 0);
	assert(eqml_set_language(&translations, "ru") == 0);
}

/* A handler assigns a text while a binding changes another one. */
static int
number_text(struct eqml_ui *ui, unsigned int uses)
{
	return (uses & EQML_USES_VALUE(0)) == 0 ? 0 :
	    eqml_ui_set(ui, 1, eqml_ui_int(ui, 0) == 0 ? "0" : "1");
}

static int
assign(struct eqml_ui *ui, size_t node, enum eqml_signal signal,
    const struct eqml_mouse *mouse)
{
	(void)signal;
	(void)mouse;
	return node == 3 && eqml_ui_int(ui, 0) == 1 ?
	    eqml_ui_set(ui, 0, "Changed") : 0;
}

static void
test_assignment_in_a_binding(void)
{
	static const int32_t ints[] = { 0 };
	const struct eqml_node with_number[] = { nodes[0], nodes[1], nodes[2],
		{ .kind = EQML_NODE_TEXT, .pixel_size = 14, .text_slot = 1,
		    .opacity_area = -1 } };
	const struct eqml_program p = { .nodes = with_number, .node_count = 4,
	    .string_count = 2, .handler = assign, .update = number_text,
	    .ints = ints, .int_count = 1 };
	const struct eqml_scene s = { .width = 100, .height = 60, .program = &p };
	struct eqml_ui *ui = eqml_ui_create(&s, NULL, NULL);

	assert(ui != NULL && eqml_ui_frame(ui) != NULL);
	assert(eqml_ui_set_int(ui, 0, 1) == 0 && eqml_ui_frame(ui) != NULL);
	assert(strcmp(eqml_ui_string(ui, 0), "Changed") == 0);
	assert(eqml_ui_retranslate(ui) == 0);
	assert(strcmp(eqml_ui_string(ui, 0), "Changed") == 0);
	eqml_ui_destroy(ui);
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

	test_count();

	/* A UI starts in the language, and can change it later. */
	ui = eqml_ui_create(&scene, NULL, NULL);
	assert(ui != NULL);
	assert(strcmp(eqml_ui_string(ui, 0), "Погашена") == 0);
	assert(strcmp(eqml_ui_frame(ui)->items[1].data.text.prefix, "Старт") == 0);
	assert(eqml_ui_set_language(ui, "") == 0);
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

	test_assignment_in_a_binding();
	test_static();
	return 0;
}
