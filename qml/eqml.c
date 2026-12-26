/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eqml.h"
#include "eqml_font8x8.h"

#define EQML_MAX_TEXT_BYTES 4096

struct text_run {
	const char *prefix;
	const char *suffix;
	char number[11];
	/* In bytes, and the length in letters. */
	size_t prefix_length;
	size_t number_length;
	size_t suffix_length;
	size_t length;
	int32_t width, height;	/* in pixels, after measure() */
};

static const struct eqml_translations *translations;
static const struct eqml_language *translated;
static char language[32];

int
eqml_set_language(const struct eqml_translations *t, const char *name)
{
	size_t i;

	if (name == NULL) {
		if (t != NULL)
			translations = t;
		translated = NULL;
		language[0] = '\0';
		return 0;
	}
	for (i = 0; t != NULL && i < t->language_count; i++) {
		if (strcmp(t->languages[i].name, name) == 0) {
			translations = t;
			translated = &t->languages[i];
			(void)snprintf(language, sizeof(language), "%s", name);
			return 0;
		}
	}
	errno = ENOENT;
	return -1;
}

const char *
eqml_language(void)
{
	return language;
}

void
eqml_select_language(const char *name)
{
	if (eqml_set_language(translations, name) == -1) {
		translated = NULL;
		(void)snprintf(language, sizeof(language), "%s", name);
	}
}

static int
compare_message(const struct eqml_message *m, const char *context,
    const char *source, const char *disambiguation)
{
	int order = strcmp(source, m->source);

	if (order == 0)
		order = strcmp(context, m->context);
	return order != 0 ? order : strcmp(disambiguation == NULL ? "" :
	    disambiguation, m->disambiguation == NULL ? "" : m->disambiguation);
}

static const char *
find_text(const char *context, const char *source, const char *disambiguation,
    int *counted)
{
	size_t low = 0, high = translations->message_count;

	while (low < high) {
		const size_t middle = low + (high - low) / 2;
		const int order = compare_message(
		    &translations->messages[middle], context, source,
		    disambiguation);

		if (order == 0) {
			*counted = translations->messages[middle].counted;
			return translated->texts[middle];
		}
		if (order < 0)
			high = middle;
		else
			low = middle + 1;
	}
	return NULL;
}

static const char *
translate(const char *context, const char *source, const char *disambiguation,
    int *counted)
{
	const char *text;

	*counted = 0;
	if (translated == NULL || context == NULL || source == NULL)
		return source;
	text = find_text(context, source, disambiguation, counted);
	if (text == NULL && disambiguation != NULL)
		text = find_text(context, source, NULL, counted);
	if (text != NULL)
		return text;
	*counted = 0;
	return source;
}

const char *
eqml_translate(const char *context, const char *source,
    const char *disambiguation)
{
	int counted;

	return translate(context, source, disambiguation, &counted);
}

int
eqml_translate_count(char *to, size_t size, const char *context,
    const char *source, const char *disambiguation, int32_t number)
{
	int counted;
	const char *text = translate(context, source, disambiguation, &counted);
	const uint32_t count = number < 0 ? 0U - (uint32_t)number :
	    (uint32_t)number;
	size_t used = 0;

	if (counted && translated->form != NULL)
		for (unsigned int form = translated->form(count); form > 0; form--)
			text += strlen(text) + 1;
	while (*text != '\0') {
		char digits[12] = { *text, '\0' };
		size_t length;

		if (text[0] == '%' && text[1] == 'n') {
			(void)snprintf(digits, sizeof(digits), "%ld",
			    (long)number);
			text++;
		}
		text++;
		length = strlen(digits);
		if (used + length >= size) {
			errno = E2BIG;
			return -1;
		}
		memcpy(to + used, digits, length);
		used += length;
	}
	to[used] = '\0';
	return 0;
}

size_t
eqml_next_letter(const char *string, uint32_t *code)
{
	const unsigned char *s = (const unsigned char *)string;
	static const uint32_t least[] = { 0x20, 0x80, 0x800, 0x10000 };
	const size_t more = s[0] < 0x80 ? 0 : (s[0] & 0xe0) == 0xc0 ? 1 :
	    (s[0] & 0xf0) == 0xe0 ? 2 : (s[0] & 0xf8) == 0xf0 ? 3 : 4;
	size_t i;

	if (more == 4)
		return 0;
	*code = more == 0 ? s[0] : s[0] & (0x3fU >> more);
	for (i = 1; i <= more; i++) {
		if ((s[i] & 0xc0) != 0x80)
			return 0;
		*code = *code << 6 | (s[i] & 0x3fU);
	}
	if (more == 0 && *code == '\n')
		return 1;
	if (*code < least[more] || (*code >= 0x7f && *code < 0xa0) ||
	    (*code >= 0xd800 && *code < 0xe000) || *code > 0x10ffff)
		return 0;
	return more + 1;
}

/* Add the letters of a string to a count. */
static int
string_length(const char *string, size_t *length, size_t *letters)
{
	size_t i = 0;

	while (string != NULL && string[i] != '\0') {
		uint32_t code;
		const size_t size = eqml_next_letter(string + i, &code);

		if (size == 0) {
			errno = EILSEQ;
			return -1;
		}
		i += size;
		if (i > EQML_MAX_TEXT_BYTES) {
			errno = E2BIG;
			return -1;
		}
		(*letters)++;
	}
	*length = i;
	return 0;
}

static const uint8_t *
find_glyph(uint32_t code)
{
	size_t low = 0;
	size_t high = sizeof(eqml_font8x8_more) / sizeof(eqml_font8x8_more[0]);

	if (code < 0x20)
		code = 0x20;
	if (code < 0x7f)
		return eqml_font8x8[code - 0x20];
	while (low < high) {
		const size_t middle = (low + high) / 2;

		if (eqml_font8x8_more[middle].code == code)
			return eqml_font8x8_more[middle].rows;
		if (eqml_font8x8_more[middle].code < code)
			low = middle + 1;
		else
			high = middle;
	}
	return code == 0xa0 ? eqml_font8x8[0] : eqml_font8x8['?' - 0x20];
}

static void
format_integer(int32_t value, char number[11], size_t *length)
{
	uint32_t magnitude;
	size_t used = 0;
	int negative = value < 0;

	/* Widen before negation so INT32_MIN is representable. */
	magnitude = negative ? (uint32_t)(-(int64_t)value) : (uint32_t)value;
	do {
		number[used++] = (char)('0' + magnitude % 10);
		magnitude /= 10;
	} while (magnitude != 0);
	if (negative)
		number[used++] = '-';
	*length = used;
}

static int
read_run(const struct eqml_scene *scene, const struct eqml_text *text,
    const int32_t *values, struct text_run *run)
{
	size_t i;

	if (text->pixel_size < 7 || text->pixel_size > 64 || text->glyph_width > 64 ||
	    (text->anchors & ~(EQML_HCENTER | EQML_VCENTER)) != 0 ||
	    text->layout.align > EQML_ALIGN_RIGHT ||
	    text->layout.wrap > EQML_WRAP) {
		errno = EINVAL;
		return -1;
	}
	memset(run, 0, sizeof(*run));
	/* The source is a better label than none for a wrong translation. */
	run->prefix = eqml_translate(text->context, text->prefix,
	    text->disambiguation);
	if (string_length(run->prefix, &run->prefix_length, &run->length) == -1) {
		run->length = 0;
		run->prefix = text->prefix;
		if (string_length(run->prefix, &run->prefix_length,
		    &run->length) == -1)
			return -1;
	}
	if (text->binding == -1)
		return 0;
	if (text->binding < 0 || (size_t)text->binding >= scene->property_count ||
	    values == NULL) {
		errno = EINVAL;
		return -1;
	}
	run->suffix = text->suffix;
	if (string_length(text->suffix, &run->suffix_length, &run->length) == -1)
		return -1;
	format_integer(values[text->binding], run->number, &run->number_length);
	run->length += run->number_length;
	for (i = 0; i < run->number_length / 2; i++) {
		char c = run->number[i];

		run->number[i] = run->number[run->number_length - i - 1];
		run->number[run->number_length - i - 1] = c;
	}
	return 0;
}

/* Take the letter at a place in bytes and move the place to the next one. */
static uint32_t
run_letter(const struct text_run *run, size_t *place)
{
	const char *string = run->prefix;
	size_t at = *place;
	uint32_t code = ' ';

	if (at >= run->prefix_length) {
		at -= run->prefix_length;
		string = run->number;
		if (at >= run->number_length) {
			at -= run->number_length;
			string = run->suffix;
		}
	}
	/* prepare_run() has checked the letters. */
	*place += string == run->number ? 1 :
	    eqml_next_letter(string + at, &code);
	return string == run->number ? (uint32_t)string[at] : code;
}

static const struct eqml_glyph *
font_glyph(const struct eqml_font *font, uint32_t code)
{
	size_t low = 0, high = font->glyph_count;

	while (low < high) {
		const size_t middle = low + (high - low) / 2;
		const struct eqml_glyph *g = &font->glyphs[middle];

		if (g->code == code)
			return g;
		if (g->code < code)
			low = middle + 1;
		else
			high = middle;
	}
	if (code == 0xa0)
		return font_glyph(font, ' ');
	return code == '?' ? NULL : font_glyph(font, '?');
}

static int32_t
bitmap_cell(const struct eqml_text *text)
{
	return text->glyph_width ? text->glyph_width : text->pixel_size;
}

/* Distances along a line are in 1/64 pixel. */
#define FINE 64

static int32_t
letter_advance(const struct eqml_text *text, uint32_t code)
{
	const struct eqml_glyph *g;

	if (text->layout.font == NULL)
		return (bitmap_cell(text) + (bitmap_cell(text) + 7) / 8) *
		    FINE;
	g = font_glyph(text->layout.font, code);
	return g != NULL ? g->advance : 0;
}

/* The change of the distance between two letters. */
static int32_t
letter_kerning(const struct eqml_text *text, uint32_t left, uint32_t right)
{
	const struct eqml_font *font = text->layout.font;
	const struct eqml_glyph *a, *b;

	if (left == 0 || font == NULL || font->kerning == NULL)
		return 0;
	a = font_glyph(font, left);
	b = font_glyph(font, right);
	if (a == NULL || b == NULL)
		return 0;
	return font->kerning[(size_t)font->classes[2 * (a - font->glyphs)] *
	    font->kerning_columns +
	    font->classes[2 * (b - font->glyphs) + 1]] * (FINE / 16);
}

/* The bitmap font has a space between its letters, but not after the last. */
static int32_t
after_last(const struct eqml_text *text)
{
	return text->layout.font == NULL ?
	    (bitmap_cell(text) + 7) / 8 * FINE : 0;
}

static int32_t
line_height(const struct eqml_text *text)
{
	if (text->layout.line_height != 0)
		return text->layout.line_height;
	return text->layout.font != NULL ? text->layout.font->line_height :
	    text->pixel_size + (text->pixel_size + 7) / 8;
}

/* The rows of the letters of a line. Lines can be nearer than this. */
static int32_t
letter_rows(const struct eqml_text *text)
{
	return text->layout.font != NULL ? text->layout.font->line_height :
	    text->pixel_size;
}

#define DOTS 0x2026

/* One line of a text: letters from a place in bytes. */
struct text_line {
	size_t place, letters;
	int32_t width;	/* in pixels, at the end of next_line() */
	int dots;	/* the line ends with "…" */
	/* The start of the next line, if there is one. */
	size_t next_place, next_letter;
	int more;
};

/* Before the first line. Also an empty text has a line. */
#define NO_LINE (struct text_line){ .more = 1 }

/* Move to the next line, the one with this number from 0. Return 0 after the
 * last one. */
static int
next_line(const struct text_run *run, const struct eqml_text *text,
    struct text_line *line, unsigned int number)
{
	const struct eqml_layout *layout = &text->layout;
	const int last = layout->max_lines != 0 &&
	    number + 1U >= layout->max_lines;
	const int wrap = layout->width == 0 || (last && layout->elide) ?
	    EQML_NO_WRAP :
	    layout->wrap;
	const int elide = layout->elide && layout->width != 0 &&
	    wrap == EQML_NO_WRAP;
	const int32_t space = after_last(text);
	const int32_t dots = elide ? letter_advance(text, DOTS) : 0;
	const int32_t limit = layout->width * FINE + space;
	size_t place = line->next_place, letter = line->next_letter;
	/* The part before the last spaces, and the part that dots can follow. */
	struct text_line word = { .more = 0 }, cut = { .more = 0 };
	uint32_t before = 0;

	if (!line->more)
		return 0;
	*line = (struct text_line){ .place = place };
	while (letter < run->length) {
		size_t after = place;
		const uint32_t code = run_letter(run, &after);
		int32_t advance;

		if (code == '\n') {
			place = after;
			letter++;
			line->more = 1;
			break;
		}
		advance = letter_advance(text, code) +
		    letter_kerning(text, before, code);
		if (code == ' ' && before != ' ') {
			word = *line;
			word.more = 1;
		}
		if (wrap != EQML_NO_WRAP && code != ' ' && line->letters != 0 &&
		    line->width + advance > limit) {
			if (word.more) {
				/* The spaces between the lines do not count. */
				*line = word;
				place = word.next_place;
				letter = word.next_letter;
				break;
			}
			if (wrap == EQML_WRAP) {
				line->more = 1;
				break;
			}
		}
		if (elide && line->width + dots <= limit)
			cut = *line;
		line->width += advance;
		line->letters++;
		letter++;
		place = after;
		before = code;
		if (code == ' ') {
			word.next_place = place;
			word.next_letter = letter;
		}
	}
	line->next_place = place;
	line->next_letter = letter;
	/* A text that continues after the last line is also too long. */
	if (elide && (line->width > limit || (last && line->more))) {
		if (line->width + dots > limit) {
			line->letters = cut.letters;
			line->width = cut.width;
		}
		line->width += dots;
		line->dots = 1;
	}
	if (last)
		line->more = 0;
	line->width = line->width > space ?
	    (line->width - space + FINE - 1) / FINE : 0;
	return 1;
}

/* Find the size of a text: that of its lines or, for a box, its width. */
static void
measure(struct text_run *run, const struct eqml_text *text)
{
	struct text_line line = NO_LINE;
	unsigned int lines = 0;

	if (text->shape_height != 0) {
		run->width = text->shape_width;
		run->height = text->shape_height;
		return;
	}
	run->width = 0;
	while (next_line(run, text, &line, lines)) {
		if (line.width > run->width)
			run->width = line.width;
		lines++;
	}
	if (text->layout.width != 0)
		run->width = text->layout.width;
	/* The last line has all of its letters, also if the lines are near. */
	run->height = (int32_t)(lines - 1) * line_height(text) +
	    (text->layout.line_height > letter_rows(text) ?
	    text->layout.line_height : letter_rows(text));
}

static int
prepare_run(const struct eqml_scene *scene, const struct eqml_text *text,
    const int32_t *values, struct text_run *run)
{
	if (read_run(scene, text, values, run) == -1)
		return -1;
	measure(run, text);
	if (run->width > UINT16_MAX || run->height > UINT16_MAX) {
		errno = E2BIG;
		return -1;
	}
	return 0;
}

static int
validate_scene(const struct eqml_scene *scene, const int32_t *values,
	const uint16_t *line, size_t line_pixels, eqml_write_row_fn write_row)
{
	size_t i;

	errno = EINVAL;
	if (scene == NULL || line == NULL || write_row == NULL ||
	    scene->width == 0 || scene->height == 0 || scene->program != NULL ||
	    line_pixels < scene->width ||
	    (scene->item_count != 0 && scene->items == NULL) ||
	    (scene->property_count != 0 &&
	    (scene->properties == NULL || values == NULL))) {
		errno = EINVAL;
		return -1;
	}
	for (i = 0; i < scene->item_count; i++) {
		const struct eqml_item *item = &scene->items[i];
		struct text_run run;

		if (item->kind == EQML_RECT || (item->kind == EQML_IMAGE &&
		    eqml_bitmap_valid(item->data.image.bitmap)))
			continue;
		if (item->kind != EQML_TEXT) {
			errno = EINVAL;
			return -1;
		}
		if (prepare_run(scene, &item->data.text, values, &run) == -1)
			return -1;
	}
	return 0;
}

static int64_t
text_top(const struct eqml_text *text, const struct text_run *run)
{
	int64_t top = text->y;

	if ((text->anchors & EQML_VCENTER) != 0)
		top += ((int64_t)text->parent_height - run->height) / 2;
	return top;
}

static int64_t
text_left(const struct eqml_text *text, const struct text_run *run)
{
	int64_t left = text->x;

	if ((text->anchors & EQML_HCENTER) != 0)
		left += ((int64_t)text->parent_width - run->width) / 2;
	return left;
}

/* Exact (value + 127) / 255 for value <= 65535, without a division. */
static inline unsigned int
divide255(unsigned int value)
{
	value += 128;
	return (value + (value >> 8)) >> 8;
}

/*
 * Blend with the exact rounding of (src * a + dst * (255 - a) + 127) / 255.
 * Red and blue share a word: each product is below 2^13, and each half has
 * 16 bits. The sum is also correct modulo 2^32 when src is below dst.
 */
static inline uint16_t
blend565(uint16_t dst, uint16_t src, unsigned int transparency)
{
	const uint32_t a = 255U - transparency;
	const uint32_t src_rb = (src & 0x001fU) | (src & 0xf800U) << 5;
	const uint32_t dst_rb = (dst & 0x001fU) | (dst & 0xf800U) << 5;
	const uint32_t src_g = (src >> 5) & 63U, dst_g = (dst >> 5) & 63U;
	uint32_t rb, g;

	if (transparency == 0)
		return src;
	rb = dst_rb * 255U + (src_rb - dst_rb) * a + 0x00800080U;
	rb = (rb + ((rb >> 8) & 0x00ff00ffU)) >> 8;
	g = divide255(dst_g * 255U + (src_g - dst_g) * a);
	return (uint16_t)((rb & 0x001fU) | (rb >> 5 & 0xf800U) | g << 5);
}

/* A word holds two pixels; the type can alias the pixel arrays. */
typedef uint32_t __attribute__((__may_alias__)) pixel_pair;

static void
fill565(uint16_t *pixels, size_t count, uint16_t color)
{
	const uint32_t pair = (uint32_t)color << 16 | color;
	pixel_pair *p;

	if (count != 0 && ((uintptr_t)pixels & 2U) != 0) {
		*pixels++ = color;
		count--;
	}
	p = (pixel_pair *)(void *)pixels;
	for (; count >= 16; count -= 16, p += 8) {
		p[0] = pair;
		p[1] = pair;
		p[2] = pair;
		p[3] = pair;
		p[4] = pair;
		p[5] = pair;
		p[6] = pair;
		p[7] = pair;
	}
	for (; count >= 2; count -= 2)
		*p++ = pair;
	if (count != 0)
		*(uint16_t *)(void *)p = color;
}

/* A place in the scene. It can be far outside of it. */
struct box {
	int64_t left, top, right, bottom;
};

static void
limit_box(struct box *box, const struct eqml_region *region)
{
	if (box->left < region->x)
		box->left = region->x;
	if (box->top < region->y)
		box->top = region->y;
	if (box->right > region->x + region->width)
		box->right = region->x + region->width;
	if (box->bottom > region->y + region->height)
		box->bottom = region->y + region->height;
}

static inline int
empty_box(const struct box *box)
{
	return box->left >= box->right || box->top >= box->bottom;
}

static uint16_t
rect_radius(const struct eqml_rect *rect)
{
	const uint16_t side = rect->width < rect->height ? rect->width :
	    rect->height;

	return rect->radius <= side / 2 ? rect->radius : side / 2;
}

/* How much of a pixel in the left upper corner is inside, from 4 x 4 samples. */
static unsigned int
corner_alpha(unsigned int x, unsigned int y, unsigned int radius)
{
	unsigned int count = 0;

	for (unsigned int i = 0; i < 16; i++) {
		const uint32_t dx = 8 * (radius - x) - 2 * (i % 4) - 1;
		const uint32_t dy = 8 * (radius - y) - 2 * (i / 4) - 1;

		count += dx * dx + dy * dy <= 64 * radius * radius;
	}
	return (count * 255 + 8) / 16;
}

/* The opacity of a pixel of a rectangle that has a legal radius. */
static unsigned int
round_alpha(uint16_t width, uint16_t height, uint16_t radius, unsigned int x,
    unsigned int y)
{
	if (x >= width / 2U)
		x = width - 1U - x;
	if (y >= height / 2U)
		y = height - 1U - y;
	return x < radius && y < radius ? corner_alpha(x, y, radius) : 255;
}

#define NEAR_LIMIT 64

/* The items to look at for each row, in paint order. */
struct near_items {
	const struct eqml_item *all; /* all items, or NULL to use the list */
	const struct eqml_item *list[NEAR_LIMIT];
	size_t count;
};

/* List the visible items that touch the region. A long list is not worth it. */
static void
find_near_items(const struct eqml_scene *scene, const int32_t *values,
    const struct eqml_region *region, struct near_items *near)
{
	size_t i;

	near->all = NULL;
	near->count = 0;
	for (i = 0; i < scene->item_count; i++) {
		const struct eqml_item *item = &scene->items[i];
		struct box box = { region->x, region->y,
		    region->x + region->width, region->y + region->height };

		if (item->transparency == 255)
			continue;
		if (item->kind == EQML_RECT) {
			box.left = item->data.rect.x;
			box.top = item->data.rect.y;
			box.right = box.left + item->data.rect.width;
			box.bottom = box.top + item->data.rect.height;
		} else if (item->kind == EQML_IMAGE) {
			box.left = item->data.image.x;
			box.top = item->data.image.y;
			box.right = box.left + item->data.image.bitmap->width;
			box.bottom = box.top + item->data.image.bitmap->height;
		} else {
			const struct eqml_text *text = &item->data.text;
			struct text_run run = { .width = text->shape_width,
			    .height = text->shape_height };

			/* The caller finds the error again. */
			if (run.height != 0 || prepare_run(scene, text, values,
			    &run) == 0) {
				box.left = text_left(text, &run);
				box.top = text_top(text, &run);
				box.right = box.left + run.width;
				box.bottom = box.top + run.height;
			}
		}
		limit_box(&box, region);
		if (item->clip.width != 0)
			limit_box(&box, &item->clip);
		if (empty_box(&box))
			continue;
		if (near->count == NEAR_LIMIT) {
			near->all = scene->items;
			near->count = scene->item_count;
			return;
		}
		near->list[near->count++] = item;
	}
}

static inline const struct eqml_item *
near_item(const struct near_items *near, size_t index)
{
	return near->all != NULL ? &near->all[index] : near->list[index];
}

/* Return the last item that hides all earlier ones on these rows, or -1. */
static ptrdiff_t
covering_item(const struct near_items *near, const struct eqml_region *region,
    unsigned int first, unsigned int end)
{
	size_t i;

	for (i = near->count; i-- > 0;) {
		const struct eqml_item *item = near_item(near, i);
		struct box box;

		if (item->transparency != 0)
			continue;
		if (item->kind == EQML_RECT && item->data.rect.radius == 0) {
			box.left = item->data.rect.x;
			box.top = item->data.rect.y;
			box.right = box.left + item->data.rect.width;
			box.bottom = box.top + item->data.rect.height;
		} else if (item->kind == EQML_IMAGE &&
		    item->data.image.bitmap->alpha == NULL) {
			box.left = item->data.image.x;
			box.top = item->data.image.y;
			box.right = box.left + item->data.image.bitmap->width;
			box.bottom = box.top + item->data.image.bitmap->height;
		} else
			continue;
		if (item->clip.width != 0)
			limit_box(&box, &item->clip);
		if (box.left <= region->x && box.top <= first &&
		    box.bottom >= end &&
		    box.right >= region->x + region->width)
			return (ptrdiff_t)i;
	}
	return -1;
}

/* The rest of a packed row. */
struct packed_row {
	const uint8_t *at, *end;
	size_t left;	/* pixels in the current group */
	int equal;	/* they all have the index at "at" */
};

static struct packed_row
open_row(const struct eqml_bitmap *bm, size_t row)
{
	const size_t offset = bm->rows[row];

	return (struct packed_row){ .at = bm->packed +
	    (offset < bm->packed_size ? offset : bm->packed_size),
	    .end = bm->packed + bm->packed_size };
}

/* Read count pixels, or skip them if to is NULL. */
static void
read_row(struct packed_row *r, const uint16_t *palette, uint16_t *to,
    size_t count)
{
	while (count != 0) {
		size_t n;

		if (r->left == 0) {
			const unsigned int c = r->at < r->end ? *r->at++ : 127;

			r->equal = c >= 128;
			r->left = r->equal ? c - 126 : c + 1;
			/* The data ends too early: repeat a color. */
			if ((size_t)(r->end - r->at) < (r->equal ? 1 : r->left)) {
				if (to != NULL)
					fill565(to, count, palette[0]);
				r->at = r->end;
				r->left = 0;
				return;
			}
		}
		n = r->left < count ? r->left : count;
		if (to != NULL && r->equal)
			fill565(to, n, palette[*r->at]);
		else if (to != NULL)
			for (size_t i = 0; i < n; i++)
				to[i] = palette[r->at[i]];
		if (to != NULL)
			to += n;
		r->left -= n;
		r->at += !r->equal ? n : r->left == 0;
		count -= n;
	}
}

void
eqml_bitmap_read(const struct eqml_bitmap *bm, uint16_t row, uint16_t first,
    uint16_t count, uint16_t *to)
{
	struct packed_row r;

	if (bm->pixels != NULL) {
		memcpy(to, bm->pixels + (size_t)row * bm->width + first,
		    count * sizeof(*to));
		return;
	}
	r = open_row(bm, row);
	read_row(&r, bm->palette, NULL, first);
	read_row(&r, bm->palette, to, count);
}

/* Draw pixels with the opacity of the image and of each pixel. */
static void
blend_pixels(uint16_t *line, const uint16_t *pixels, const uint8_t *alpha,
    size_t length, uint8_t transparency)
{
	for (size_t i = 0; i < length; i++) {
		unsigned int opacity = alpha == NULL ? 255U : alpha[i];

		if (opacity == 0)
			continue;
		if (transparency != 0)
			opacity = divide255(opacity * (255U - transparency));
		line[i] = blend565(line[i], pixels[i], 255U - opacity);
	}
}

static void
draw_image_row(const struct eqml_region *region, const struct eqml_image *img,
    uint16_t y, uint16_t *line, uint8_t transparency)
{
	const struct eqml_bitmap *bm = img->bitmap;
	int64_t row = (int64_t)y - img->y;
	int64_t left = img->x, right = left + bm->width;
	size_t offset, length;

	if (row < 0 || row >= bm->height || transparency == 255)
		return;
	if (left < region->x)
		left = region->x;
	if (right > region->x + region->width)
		right = region->x + region->width;
	if (right <= left)
		return;
	offset = (size_t)row * bm->width + (size_t)(left - img->x);
	length = (size_t)(right - left);
	line += (size_t)left;
	if (bm->alpha == NULL && transparency == 0) {
		eqml_bitmap_read(bm, (uint16_t)row, (uint16_t)(left - img->x),
		    (uint16_t)length, line);
		return;
	}
	if (bm->pixels != NULL) {
		blend_pixels(line, bm->pixels + offset, bm->alpha == NULL ? NULL :
		    bm->alpha + offset, length, transparency);
		return;
	}
	{
		struct packed_row r = open_row(bm, (size_t)row);

		read_row(&r, bm->palette, NULL, (size_t)(left - img->x));
		for (size_t i = 0; i < length;) {
			uint16_t part[64];
			const size_t n = length - i < 64 ? length - i : 64;

			read_row(&r, bm->palette, part, n);
			blend_pixels(line + i, part, bm->alpha == NULL ? NULL :
			    bm->alpha + offset + i, n, transparency);
			i += n;
		}
	}
}

static void
draw_rect_row(const struct eqml_region *region, const struct eqml_rect *rect,
    uint16_t y, uint16_t *line, uint8_t transparency)
{
	struct box box = { rect->x, rect->y, (int64_t)rect->x + rect->width,
	    (int64_t)rect->y + rect->height };
	const struct eqml_region row = { region->x, y, region->width, 1 };
	const uint16_t radius = rect_radius(rect);
	const int64_t left = rect->x, right = box.right;
	const int64_t near = y - (int64_t)rect->y < box.bottom - 1 - y ?
	    y - (int64_t)rect->y : box.bottom - 1 - y;

	limit_box(&box, &row);
	if (empty_box(&box))
		return;
	if (near < radius) {
		for (unsigned int i = 0; i < radius; i++) {
			const unsigned int alpha = divide255(corner_alpha(i,
			    (unsigned int)near, radius) *
			    (255U - transparency));
			const int64_t ends[2] = { left + i, right - 1 - i };

			for (int k = 0; k < 2; k++)
				if (ends[k] >= box.left && ends[k] < box.right)
					line[ends[k]] = blend565(line[ends[k]],
					    rect->color, 255U - alpha);
		}
		if (box.left < left + radius)
			box.left = left + radius;
		if (box.right > right - radius)
			box.right = right - radius;
	}
	if (box.left >= box.right)
		return;
	if (transparency == 0) {
		fill565(line + box.left, (size_t)(box.right - box.left),
		    rect->color);
		return;
	}
	for (int64_t x = box.left; x < box.right; x++)
		line[x] = blend565(line[x], rect->color, transparency);
}

void
eqml_round_mask(uint16_t width, uint16_t height, uint16_t radius,
    uint8_t *mask, size_t pitch)
{
	for (unsigned int y = 0; y < height; y++, mask += pitch) {
		memset(mask, 255, width);
		if (y >= radius && y < (unsigned int)height - radius)
			continue;
		for (unsigned int x = 0; x < radius; x++)
			mask[x] = mask[width - 1U - x] = (uint8_t)round_alpha(
			    width, height, radius, x, y);
	}
}

/* Where the letters go: a row of pixels that take a color, or of a mask. Only
 * the columns from first to end change. */
struct text_target {
	uint16_t *line;		/* or NULL */
	uint8_t *mask;
	int64_t first, end;
	uint16_t color;
	uint8_t transparency;
};

static inline void
put_pixel(const struct text_target *to, int64_t x, unsigned int alpha)
{
	if (to->line == NULL) {
		if (alpha > to->mask[x])
			to->mask[x] = (uint8_t)alpha;
		return;
	}
	if (to->transparency != 0)
		alpha = divide255(alpha * (255U - to->transparency));
	to->line[x] = blend565(to->line[x], to->color, 255U - alpha);
}

/* The rows and columns of the 8 x 8 bitmap that a row of pixels samples. */
struct bitmap_sample {
	unsigned int cell, y, y_end;
	uint8_t columns[64];
};

static void
sample_bitmap(const struct eqml_text *text, unsigned int row,
    struct bitmap_sample *sample)
{
	const unsigned int size = text->pixel_size;
	const unsigned int cell = (unsigned int)bitmap_cell(text);

	sample->cell = cell;
	if (size == 7) {
		sample->y = row * 8 / 7;
		sample->y_end = (row + 1) * 8 / 7;
	} else {
		sample->y = (row * 2 + 1) * 8 / (size * 2);
		sample->y_end = sample->y + 1;
	}
	for (unsigned int x = 0; x < cell; x++) {
		if (cell < 8)
			sample->columns[x] = (uint8_t)((1U << (x + 1) * 8 /
			    cell) - (1U << x * 8 / cell));
		else
			sample->columns[x] = (uint8_t)(1U << (x * 2 + 1) * 8 /
			    (cell * 2));
	}
}

static void
draw_bitmap_letter(const struct bitmap_sample *sample, uint32_t code,
    int64_t left, const struct text_target *to)
{
	const uint8_t *glyph = find_glyph(code);
	unsigned int bits = 0;

	for (unsigned int y = sample->y; y < sample->y_end; y++)
		bits |= glyph[y];
	for (unsigned int x = 0; bits != 0 && x < sample->cell; x++)
		if ((bits & sample->columns[x]) != 0 &&
		    left + x >= to->first && left + x < to->end)
			put_pixel(to, left + x, 255);
}

static void
draw_glyph(const struct eqml_font *font, uint32_t code, int32_t row,
    int64_t left, const struct text_target *to)
{
	const struct eqml_glyph *g = font_glyph(font, code);
	const uint8_t *pixels;

	if (g == NULL || row < g->top || row >= g->top + g->height)
		return;
	left += g->left;
	pixels = font->pixels + g->offset +
	    (size_t)(row - g->top) * ((g->width + 1U) / 2);
	for (unsigned int x = 0; x < g->width; x++) {
		const unsigned int value = x % 2 == 0 ? pixels[x / 2] >> 4 :
		    pixels[x / 2] & 15U;

		if (value != 0 && left + x >= to->first && left + x < to->end)
			put_pixel(to, left + x, value * 17);
	}
}

/* The lines that are above all of the next rows. */
struct text_above {
	struct text_line line;
	unsigned int count;
};
#define NOTHING_ABOVE (struct text_above){ .line = NO_LINE }

/* Draw the row of a text that is row pixels below its top. A caller that draws
 * the rows from top to bottom keeps the lines above, which saves time. */
static void
draw_text_row(const struct eqml_text *text, const struct text_run *run,
    int64_t left, int32_t row, struct text_above *above,
    const struct text_target *to)
{
	const struct eqml_font *font = text->layout.font;
	const int32_t height = line_height(text), rows = letter_rows(text);
	struct text_line line = above->line;
	struct text_target box = *to;

	/* A pixel processor gets the mask of the box, so nothing is outside. */
	if (box.first < left)
		box.first = left;
	if (box.end > left + run->width)
		box.end = left + run->width;
	/* Near lines have common rows. */
	row -= (int32_t)above->count * height;
	for (unsigned int number = above->count; row >= 0 &&
	    next_line(run, text, &line, number); number++, row -= height) {
		struct bitmap_sample sample;
		int64_t x = left;
		size_t place = line.place;
		uint32_t before = 0;

		if (row >= rows) {
			above->line = line;
			above->count = number + 1;
			continue;
		}
		if (font == NULL)
			sample_bitmap(text, (unsigned int)row, &sample);
		if (text->layout.align == EQML_ALIGN_HCENTER)
			x += (run->width - line.width) / 2;
		else if (text->layout.align == EQML_ALIGN_RIGHT)
			x += run->width - line.width;
		x *= FINE;
		for (size_t i = 0; i < line.letters + (line.dots != 0); i++) {
			const uint32_t code = i < line.letters ?
			    run_letter(run, &place) : DOTS;
			const int32_t advance = letter_advance(text, code);

			int64_t at;

			/* next_line() has no kerning before the dots. */
			if (i < line.letters)
				x += letter_kerning(text, before, code);
			before = code;
			/* Not a division: x can be negative. */
			at = (x + FINE / 2) >> 6;

			/* No letter starts so far before its place. */
			if (at >= box.end + 128)
				break;
			if (font != NULL)
				draw_glyph(font, code, row, at, &box);
			else if (at < box.end &&
			    at + advance / FINE > box.first)
				draw_bitmap_letter(&sample, code, at, &box);
			x += advance;
		}
	}
}

int
eqml_render_region(const struct eqml_scene *scene, const int32_t *values,
    const struct eqml_region *region,
    uint16_t *line, size_t line_pixels, eqml_write_row_fn write_row,
    void *cookie)
{
	struct near_items near;
	uint16_t y;

	if (validate_scene(scene, values, line, line_pixels, write_row) == -1)
		return -1;
	if (region == NULL || region->x + region->width > scene->width ||
	    region->y + region->height > scene->height) {
		errno = EINVAL;
		return -1;
	}
	if (region->width == 0 || region->height == 0)
		return 0;
	find_near_items(scene, values, region, &near);
	for (y = region->y; y < region->y + region->height; y++) {
		const ptrdiff_t cover = covering_item(&near, region, y,
		    y + 1U);
		size_t i;

		if (cover < 0)
			fill565(line + region->x, region->width,
			    scene->background);
		for (i = cover < 0 ? 0 : (size_t)cover; i < near.count; i++) {
			const struct eqml_item *item = near_item(&near, i);

			struct eqml_region part = *region;

			if (item->clip.width != 0) {
				struct box box = { region->x, y,
				    region->x + region->width, y + 1 };

				limit_box(&box, &item->clip);
				if (empty_box(&box))
					continue;
				part.x = (uint16_t)box.left;
				part.width = (uint16_t)(box.right - box.left);
			}
			if (item->kind == EQML_IMAGE) {
				draw_image_row(&part, &item->data.image, y,
				    line, item->transparency);
				continue;
			}
			if (item->kind == EQML_RECT) {
				draw_rect_row(&part, &item->data.rect, y, line,
				    item->transparency);
				continue;
			}
			if (item->kind == EQML_TEXT) {
				const struct eqml_text *text = &item->data.text;
				const struct text_target to = { .line = line,
				    .first = part.x,
				    .end = part.x + part.width,
				    .color = text->color,
				    .transparency = item->transparency };
				struct text_above above = NOTHING_ABOVE;
				struct text_run run;
				int64_t row;

				if (prepare_run(scene, text, values, &run) == -1)
					return -1;
				row = y - text_top(text, &run);
				if (row >= 0 && row < run.height)
					draw_text_row(text, &run,
					    text_left(text, &run), (int32_t)row,
					    &above, &to);
			}
		}
		errno = 0;
		if (write_row(cookie, y, line + region->x, region->width) == -1) {
			if (errno == 0)
				errno = EIO;
			return -1;
		}
	}
	return 0;
}

/* Limit a draw to the region and the clip of its item. Return 0 if nothing
 * stays. */
static int
clip_draw(const struct eqml_region *region, const struct eqml_item *item,
    int32_t x, int32_t y, uint16_t width, uint16_t height,
    struct eqml_draw *draw)
{
	struct box box = { x, y, (int64_t)x + width, (int64_t)y + height };

	limit_box(&box, region);
	if (item->clip.width != 0)
		limit_box(&box, &item->clip);
	if (empty_box(&box))
		return 0;
	draw->x = (uint16_t)box.left;
	draw->y = (uint16_t)box.top;
	draw->width = (uint16_t)(box.right - box.left);
	draw->height = (uint16_t)(box.bottom - box.top);
	draw->source_x = (uint16_t)(box.left - x);
	draw->source_y = (uint16_t)(box.top - y);
	return 1;
}

/* A mask of a small shape is cheaper than some draws. A larger one has a mask
 * only for the parts with the corners. */
#define SMALL_SHAPE 4096

/* Add the draws of a rectangle. Return the new count, or 0 for too many. */
static size_t
compose_rect(const struct eqml_region *region, const struct eqml_item *item,
    struct eqml_draw *draws, size_t count, size_t limit)
{
	const struct eqml_rect *rect = &item->data.rect;
	const uint16_t radius = rect_radius(rect);
	const uint16_t caps = (uint16_t)(2 * radius);
	const int whole = radius == 0 || rect->height == caps ||
	    (size_t)rect->width * rect->height <= SMALL_SHAPE;

	for (int part = whole ? 2 : 0; part < 3; part++) {
		struct eqml_draw draw = { .color = rect->color,
		    .opacity = (uint8_t)(255 - item->transparency) };
		int64_t y = rect->y;
		uint16_t height = rect->height;

		if (!whole && part == 1) {
			y += radius;
			height = (uint16_t)(height - caps);
		} else if (radius != 0) {
			draw.radius = radius;
			draw.shape_width = rect->width;
			draw.shape_height = whole ? height : caps;
			if (!whole) {
				y += part == 0 ? 0 : height - radius;
				height = radius;
			}
		}
		draw.kind = draw.radius != 0 || item->transparency != 0 ?
		    EQML_PAINT : EQML_FILL;
		if (y > INT32_MAX || !clip_draw(region, item, rect->x,
		    (int32_t)y, rect->width, height, &draw))
			continue;
		if (!whole && part == 2)
			draw.source_y = (uint16_t)(draw.source_y + radius);
		if (count == limit)
			return 0;
		draws[count++] = draw;
	}
	return count;
}

/* FNV-1a, a hash that needs no table. */
static uint64_t
hash_byte(uint64_t hash, unsigned int byte)
{
	return (hash ^ byte) * 0x100000001b3ULL;
}

static uint64_t
hash_number(uint64_t hash, uint64_t number, unsigned int bytes)
{
	for (; bytes-- > 0; number >>= 8)
		hash = hash_byte(hash, number & 0xff);
	return hash;
}

static uint64_t
text_key(const struct text_run *run, const struct eqml_text *text)
{
	const struct eqml_layout *layout = &text->layout;
	uint64_t hash = 0xcbf29ce484222325ULL;
	size_t i, place = 0;

	hash = hash_byte(hash, text->pixel_size);
	hash = hash_byte(hash, text->glyph_width);
	hash = hash_number(hash, (uintptr_t)layout->font, sizeof(uintptr_t));
	hash = hash_number(hash, layout->width, 2);
	hash = hash_byte(hash, layout->line_height);
	hash = hash_byte(hash, layout->max_lines);
	hash = hash_byte(hash, layout->align | (unsigned int)layout->wrap << 2 |
	    (layout->elide != 0 ? 16U : 0));
	for (i = 0; i < run->length; i++)
		hash = hash_number(hash, run_letter(run, &place), 3);
	return hash;
}

int
eqml_text_shape(const struct eqml_scene *scene, const int32_t *values,
    const struct eqml_text *text, struct eqml_text_shape *shape)
{
	struct text_run run;

	if (prepare_run(scene, text, values, &run) == -1)
		return -1;
	shape->width = (size_t)run.width;
	shape->height = (size_t)run.height;
	shape->key = text_key(&run, text);
	return 0;
}

int
eqml_text_mask(const struct eqml_scene *scene, const int32_t *values,
    const struct eqml_text *text, uint8_t *mask, size_t pitch)
{
	struct text_above above = NOTHING_ABOVE;
	struct text_run run;

	if (prepare_run(scene, text, values, &run) == -1)
		return -1;
	if ((size_t)run.width > pitch) {
		errno = EINVAL;
		return -1;
	}
	for (int32_t row = 0; row < run.height; row++, mask += pitch) {
		const struct text_target to = { .mask = mask,
		    .end = run.width };

		memset(mask, 0, (size_t)run.width);
		draw_text_row(text, &run, 0, row, &above, &to);
	}
	return 0;
}

int
eqml_text_draw(const struct eqml_text *text, uint16_t *pixels, size_t pitch,
    const struct eqml_region *region)
{
	struct text_target to = { .first = region->x,
	    .end = region->x + region->width, .color = text->color };
	struct text_above above = NOTHING_ABOVE;
	struct text_run run;
	int64_t left, top;

	if (text->binding != -1 || (size_t)to.end > pitch) {
		errno = EINVAL;
		return -1;
	}
	if (prepare_run(NULL, text, NULL, &run) == -1)
		return -1;
	left = text_left(text, &run);
	top = text_top(text, &run);
	for (uint32_t y = region->y; y < (uint32_t)region->y + region->height;
	    y++) {
		if (y < top || y >= top + run.height)
			continue;
		to.line = pixels + y * pitch;
		draw_text_row(text, &run, left, (int32_t)(y - top), &above,
		    &to);
	}
	return 0;
}

size_t
eqml_compose_region(const struct eqml_scene *scene, const int32_t *values,
    const struct eqml_region *region, struct eqml_draw *draws, size_t limit)
{
	struct near_items near;
	ptrdiff_t cover;
	size_t i, count = 0;

	if (scene == NULL || region == NULL || draws == NULL || limit == 0 ||
	    region->width == 0 || region->height == 0 ||
	    region->x + region->width > scene->width ||
	    region->y + region->height > scene->height ||
	    (scene->item_count != 0 && scene->items == NULL))
		return 0;
	for (i = 0; i < scene->item_count; i++)
		if (scene->items[i].kind == EQML_IMAGE &&
		    !eqml_bitmap_valid(scene->items[i].data.image.bitmap))
			return 0;
	find_near_items(scene, values, region, &near);
	cover = covering_item(&near, region, region->y,
	    (unsigned int)region->y + region->height);
	if (cover < 0)
		draws[count++] = (struct eqml_draw){ .kind = EQML_FILL,
		    .x = region->x, .y = region->y, .width = region->width,
		    .height = region->height, .color = scene->background };
	for (i = cover < 0 ? 0 : (size_t)cover; i < near.count; i++) {
		const struct eqml_item *item = near_item(&near, i);
		struct eqml_draw draw = { .kind = EQML_FILL,
		    .opacity = (uint8_t)(255 - item->transparency) };

		if (item->transparency == 255)
			continue;
		if (item->kind == EQML_RECT) {
			count = compose_rect(region, item, draws, count, limit);
			if (count == 0)
				return 0;
			continue;
		} else if (item->kind == EQML_IMAGE) {
			const struct eqml_image *image = &item->data.image;

			draw.bitmap = image->bitmap;
			draw.kind = image->bitmap->alpha != NULL ||
			    item->transparency != 0 ? EQML_BLEND : EQML_COPY;
			if (!clip_draw(region, item, image->x, image->y,
			    image->bitmap->width, image->bitmap->height, &draw))
				continue;
		} else if (item->kind == EQML_TEXT) {
			const struct eqml_text *text = &item->data.text;
			struct text_run run;
			int64_t left, top;

			if (prepare_run(scene, text, values, &run) == -1)
				return 0;
			left = text_left(text, &run);
			top = text_top(text, &run);
			if (left < INT32_MIN || left > INT32_MAX ||
			    top < INT32_MIN || top > INT32_MAX)
				return 0;
			draw.kind = EQML_PAINT;
			draw.color = text->color;
			draw.text = text;
			if (!clip_draw(region, item, (int32_t)left, (int32_t)top,
			    (uint16_t)run.width, (uint16_t)run.height, &draw))
				continue;
		} else
			return 0;
		if (count == limit)
			return 0;
		draws[count++] = draw;
	}
	return count;
}

int
eqml_render(const struct eqml_scene *scene, const int32_t *values,
    uint16_t *line, size_t line_pixels, eqml_write_row_fn write_row,
    void *cookie)
{
	if (scene == NULL) {
		errno = EINVAL;
		return -1;
	}
	const struct eqml_region full = { 0, 0, scene->width, scene->height };
	return eqml_render_region(scene, values, &full, line, line_pixels, write_row, cookie);
}
