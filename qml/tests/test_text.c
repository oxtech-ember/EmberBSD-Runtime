/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

/* The lines of a text and the glyphs of a font. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "eqml_input.h"

#define ADVANCE 10
#define HEIGHT 12
#define SIDE 200

/* Each glyph shows its number in one row of 8 pixels, thus the test can read
 * the picture. The letter at 0 is wrong on purpose: it is not in the text. */
static const uint16_t codes[] = { ' ', '?', 'a', 'b', 'c', 'd', 0x44f, 0x2026 };
static const char *const names[] = { " ", "?", "a", "b", "c", "d", "я", "…" };
#define COUNT (sizeof(codes) / sizeof(codes[0]))

static struct eqml_glyph glyphs[COUNT];
static uint8_t glyph_pixels[COUNT * 4];
static struct eqml_font font = { .glyphs = glyphs, .glyph_count = COUNT,
	.pixels = glyph_pixels, .line_height = HEIGHT };

static void
make_font(void)
{
	for (size_t i = 0; i < COUNT; i++) {
		glyphs[i] = (struct eqml_glyph){ .code = codes[i], .width = 8,
		    .height = 1, .advance = ADVANCE * 64, .left = 1, .top = 3,
		    .offset = (uint32_t)(4 * i) };
		for (int bit = 0; bit < 4; bit++)
			if (((i + 1) >> bit & 1) != 0)
				glyph_pixels[4 * i + (size_t)bit] = 0xf0;
	}
}

/* Return the text that is in the picture, with "|" between the lines. */
static const char *
read_picture(const struct eqml_text *text)
{
	static uint16_t pixels[SIDE * SIDE];
	static char result[512];
	const struct eqml_region all = { 0, 0, SIDE, SIDE };
	struct eqml_text_shape shape;

	memset(pixels, 0, sizeof(pixels));
	result[0] = '\0';
	assert(eqml_text_shape(NULL, NULL, text, &shape) == 0);
	assert(eqml_text_draw(text, pixels, SIDE, &all) == 0);
	for (size_t y = 0; y < shape.height; y += HEIGHT) {
		if (y != 0)
			strcat(result, "|");
		for (size_t x = 0; x + ADVANCE <= shape.width; x += ADVANCE) {
			const uint16_t *p = pixels + (y + 3) * SIDE + x + 1;
			size_t number = 0;

			for (size_t bit = 0; bit < 4; bit++)
				number |= (size_t)(p[2 * bit] != 0) << bit;
			strcat(result, number == 0 ? "_" : names[number - 1]);
		}
	}
	return result;
}

static void
expect(const char *string, struct eqml_layout layout, const char *want)
{
	struct eqml_text text = { .prefix = string, .binding = -1,
	    .pixel_size = 16, .color = 0xffff, .layout = layout };
	const char *got;

	text.layout.font = &font;
	got = read_picture(&text);
	if (strcmp(got, want) != 0) {
		fprintf(stderr, "%s: got %s, want %s\n", string, got, want);
		assert(0);
	}
}

static void
test_lines(void)
{
	const struct eqml_layout plain = { .width = 0 };
	const struct eqml_layout word = { .width = 50, .wrap = EQML_WORD_WRAP };
	const struct eqml_layout any = { .width = 50, .wrap = EQML_WRAP };
	const struct eqml_layout dots = { .width = 50, .elide = 1 };
	const struct eqml_layout two = { .width = 50, .wrap = EQML_WRAP,
	    .elide = 1, .max_lines = 2 };

	expect("ab я", plain, "ab я");
	expect("ab\ncda", plain, "ab_|cda");
	expect("ab\n\nc", plain, "ab|__|c_");
	expect("a\n", plain, "a|_");
	expect("xa", plain, "?a");

	expect("ab cd", word, "ab cd");
	expect("ab  cda b", word, "ab___|cda b");
	expect("abc abcdabc d", word, "abc__|abcda|d____");
	expect("abcdabcd", word, "abcda");
	expect("abcdabcd a", any, "abcda|bcd a");
	expect("ab cdabcd", any, "ab___|cdabc|d____");
	expect("ab \ncd", word, "ab __|cd___");
	expect("abcda ", word, "abcda");

	expect("abcda", dots, "abcda");
	expect("abcdab", dots, "abcd…");
	expect("abcdab\ncd", dots, "abcd…|cd___");
	expect("ab cdab cdab cd", two, "ab___|cdab…");
	expect("ab\nc\nd", two, "ab___|c…___");
	expect("ab\ncd", two, "ab___|cd___");

	expect("ab cdab cd", (struct eqml_layout){ .width = 50,
	    .wrap = EQML_WORD_WRAP, .max_lines = 1,
	    .align = EQML_ALIGN_RIGHT }, "___ab");
	expect("a\nbcd", (struct eqml_layout){ .align = EQML_ALIGN_RIGHT },
	    "__a|bcd");
	expect("a\nbcd", (struct eqml_layout){ .align = EQML_ALIGN_HCENTER },
	    "_a_|bcd");
	expect("ab", (struct eqml_layout){ .width = 60,
	    .align = EQML_ALIGN_HCENTER }, "__ab__");
}

static void
test_shape(void)
{
	struct eqml_text text = { .prefix = "ab\ncd", .binding = -1,
	    .pixel_size = 16, .color = 0xffff, .layout = { .font = &font } };
	struct eqml_text_shape shape, other;
	uint16_t pixels[40 * 30] = { 0 }, near[40 * 30] = { 0 };
	const struct eqml_region part = { 11, 0, 5, 30 };

	assert(eqml_text_shape(NULL, NULL, &text, &shape) == 0);
	assert(shape.width == 20 && shape.height == 2 * HEIGHT);
	text.layout.line_height = 15;
	assert(eqml_text_shape(NULL, NULL, &text, &other) == 0);
	assert(other.height == 30 && other.key != shape.key);
	/* Near lines: the first one goes on in the rows of the second one, and
	 * the last one is complete. */
	text.layout.line_height = 2;
	glyphs[2].top = 3;
	glyphs[4].top = 10;
	assert(eqml_text_shape(NULL, NULL, &text, &other) == 0);
	assert(other.height == 2 + HEIGHT);
	assert(eqml_text_draw(&text, near, 40, &(struct eqml_region){ 0, 0, 40,
	    30 }) == 0);
	assert(near[3 * 40 + 1] != 0 && near[12 * 40 + 1] != 0);
	glyphs[4].top = 3;
	text.layout.line_height = 15;
	/* Parts of a pixel add up: 3 x 10.4 pixels. */
	text.prefix = "aaa";
	glyphs[2].advance = 666;
	assert(eqml_text_shape(NULL, NULL, &text, &other) == 0);
	assert(other.width == 32);
	memset(near, 0, sizeof(near));
	assert(eqml_text_draw(&text, near, 40, &(struct eqml_region){ 0, 0, 40,
	    30 }) == 0);
	assert(near[3 * 40 + 11] != 0 && near[3 * 40 + 21] == 0 &&
	    near[3 * 40 + 22] != 0);
	glyphs[2].advance = ADVANCE * 64;
	/* An empty label has the height of a line. */
	text.prefix = "";
	assert(eqml_text_shape(NULL, NULL, &text, &shape) == 0);
	assert(shape.width == 0 && shape.height == 15);
	/* The bitmap font has a space between lines, but not at the end. */
	text.layout = (struct eqml_layout){ .width = 0 };
	text.prefix = "a\nb";
	assert(eqml_text_shape(NULL, NULL, &text, &shape) == 0);
	assert(shape.width == 16 && shape.height == 16 + 2 + 16);

	/* A part of a picture, and shades between the color and the picture. */
	text.layout.font = &font;
	text.prefix = "aa";
	glyph_pixels[4 * 2 + 0] = 0x80;
	assert(eqml_text_draw(&text, pixels, 40, &part) == 0);
	assert(pixels[3 * 40 + 1] == 0);
	assert(pixels[3 * 40 + 11] == ((17 << 11) | (34 << 5) | 17));
	assert(pixels[3 * 40 + 13] == 0xffff);
	glyph_pixels[4 * 2 + 0] = 0xf0;
	text.binding = 0;
	assert(eqml_text_draw(&text, pixels, 40, &part) == -1 && errno == EINVAL);
	text.binding = -1;
	text.layout.align = 9;
	assert(eqml_text_draw(&text, pixels, 40, &part) == -1 && errno == EINVAL);
}

/* A UI places a label by its real size, and measures it again after a change. */
static void
test_ui(void)
{
	static const struct eqml_node nodes[] = {
		{ .kind = EQML_NODE_RECT, .parent = -1, .width = 100,
		    .height = 60, .text_slot = -1, .opacity_area = -1 },
		{ .kind = EQML_NODE_TEXT, .text = "ab", .pixel_size = 16,
		    .anchors = EQML_HCENTER | EQML_VCENTER,
		    .opacity_area = -1, .layout = { .font = &font } }
	};
	static const struct eqml_program program = {
		.nodes = nodes, .node_count = 2, .string_count = 1 };
	static const struct eqml_scene scene = { .width = 100, .height = 60,
	    .program = &program };
	struct eqml_ui *ui = eqml_ui_create(&scene, NULL, NULL);
	const struct eqml_text *text;

	assert(ui != NULL);
	text = &eqml_ui_frame(ui)->items[1].data.text;
	assert(text->x == 40 && text->y == 24);
	assert(text->shape_width == 20 && text->shape_height == HEIGHT);
	assert(eqml_ui_set(ui, 0, "abcd\na") == 0);
	text = &eqml_ui_frame(ui)->items[1].data.text;
	assert(text->x == 30 && text->y == 18);
	eqml_ui_destroy(ui);
}

/* The letters "ab" come nearer by 1.5 pixels, and "a…" is as before. */
static void
test_kerning(void)
{
	static uint8_t classes[2 * COUNT];
	static const int8_t kerning[] = { 0, 0, 0, -24 };
	struct eqml_text text = { .binding = -1, .pixel_size = 16,
	    .layout = { .font = &font } };
	struct eqml_text_shape shape;
	static const struct { const char *text; size_t width; } want[] = {
		{ "a", 10 }, { "ab", 19 }, { "abab", 37 }, { "ba", 20 },
		{ "a\nb", 10 }, { "aa", 20 }
	};
	uint8_t mask[HEIGHT * 32];

	for (size_t i = 0; i < COUNT; i++) {
		classes[2 * i] = codes[i] == 'a';
		classes[2 * i + 1] = codes[i] == 'b';
	}
	font.classes = classes;
	font.kerning = kerning;
	font.kerning_columns = 2;
	for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
		text.prefix = want[i].text;
		assert(eqml_text_shape(NULL, NULL, &text, &shape) == 0 &&
		    shape.width == want[i].width);
	}
	text.prefix = "ab";
	assert(eqml_text_mask(NULL, NULL, &text, mask, 32) == 0);
	/* 10 - 1.5 pixels is 9 after the rounding, and b has pixel 4. */
	assert(mask[3 * 32 + 1] == 255 && mask[3 * 32 + 9 + 1 + 4] == 255);
	/* A break of the line has no kerning. */
	text.prefix = "a ab";
	text.layout.width = 35;
	text.layout.wrap = EQML_WRAP;
	assert(eqml_text_shape(NULL, NULL, &text, &shape) == 0 &&
	    shape.height == 2 * HEIGHT);
	text.layout.width = 39;
	assert(eqml_text_shape(NULL, NULL, &text, &shape) == 0 &&
	    shape.height == HEIGHT);
	font.kerning = NULL;
}

int
main(void)
{
	make_font();
	test_lines();
	test_shape();
	test_ui();
	test_kerning();
	return 0;
}
