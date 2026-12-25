/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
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
};

static const struct eqml_translations *translations;
static const char *const *translated;

int
eqml_set_language(const struct eqml_translations *t, const char *name)
{
	size_t i;

	if (name == NULL) {
		translated = NULL;
		return 0;
	}
	for (i = 0; t != NULL && i < t->language_count; i++) {
		if (strcmp(t->languages[i].name, name) == 0) {
			translations = t;
			translated = t->languages[i].texts;
			return 0;
		}
	}
	errno = ENOENT;
	return -1;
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
find_text(const char *context, const char *source, const char *disambiguation)
{
	size_t low = 0, high = translations->message_count;

	while (low < high) {
		const size_t middle = low + (high - low) / 2;
		const int order = compare_message(
		    &translations->messages[middle], context, source,
		    disambiguation);

		if (order == 0)
			return translated[middle];
		if (order < 0)
			high = middle;
		else
			low = middle + 1;
	}
	return NULL;
}

const char *
eqml_translate(const char *context, const char *source,
    const char *disambiguation)
{
	const char *text;

	if (translated == NULL || context == NULL || source == NULL)
		return source;
	text = find_text(context, source, disambiguation);
	if (text == NULL && disambiguation != NULL)
		text = find_text(context, source, NULL);
	return text != NULL ? text : source;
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
prepare_run(const struct eqml_scene *scene, const struct eqml_text *text,
    const int32_t *values, struct text_run *run)
{
	size_t i;

	if (text->pixel_size < 7 || text->pixel_size > 64 || text->glyph_width > 64 ||
	    (text->anchors & ~(EQML_HCENTER | EQML_VCENTER)) != 0) {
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
text_width(const struct text_run *run, const struct eqml_text *text)
{
	int64_t cell = text->glyph_width ? text->glyph_width : text->pixel_size;
	int64_t spacing = (cell + 7) / 8;

	if (run->length == 0)
		return 0;
	return (int64_t)run->length * (cell + spacing) - spacing;
}

static int64_t
text_top(const struct eqml_text *text)
{
	int64_t top = text->y;

	if ((text->anchors & EQML_VCENTER) != 0)
		top += ((int64_t)text->parent_height - text->pixel_size) / 2;
	return top;
}

static int64_t
text_left(const struct eqml_text *text, const struct text_run *run)
{
	int64_t left = text->x;

	if ((text->anchors & EQML_HCENTER) != 0)
		left += ((int64_t)text->parent_width - text_width(run, text)) / 2;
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

#define NEAR_LIMIT 64

/* The items to look at for each row, in paint order. */
struct near_items {
	const struct eqml_item *all; /* all items, or NULL to use the list */
	const struct eqml_item *list[NEAR_LIMIT];
	size_t count;
};

/* List the visible items that touch the region. A long list is not worth it. */
static void
find_near_items(const struct eqml_scene *scene, const struct eqml_region *region,
    struct near_items *near)
{
	size_t i;

	near->all = NULL;
	near->count = 0;
	for (i = 0; i < scene->item_count; i++) {
		const struct eqml_item *item = &scene->items[i];
		int64_t left = region->x, width = region->width, top, height;

		if (item->transparency == 255)
			continue;
		if (item->kind == EQML_RECT) {
			left = item->data.rect.x;
			width = item->data.rect.width;
			top = item->data.rect.y;
			height = item->data.rect.height;
		} else if (item->kind == EQML_IMAGE) {
			left = item->data.image.x;
			width = item->data.image.bitmap->width;
			top = item->data.image.y;
			height = item->data.image.bitmap->height;
		} else {
			top = text_top(&item->data.text);
			height = item->data.text.pixel_size;
		}
		if (left >= region->x + region->width || left + width <= region->x ||
		    top >= region->y + region->height || top + height <= region->y)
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
		int64_t left, top, width, height;

		if (item->transparency != 0)
			continue;
		if (item->kind == EQML_RECT) {
			left = item->data.rect.x;
			top = item->data.rect.y;
			width = item->data.rect.width;
			height = item->data.rect.height;
		} else if (item->kind == EQML_IMAGE &&
		    item->data.image.bitmap->alpha == NULL) {
			left = item->data.image.x;
			top = item->data.image.y;
			width = item->data.image.bitmap->width;
			height = item->data.image.bitmap->height;
		} else
			continue;
		if (left <= region->x && top <= first && top + height >= end &&
		    left + width >= region->x + region->width)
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
draw_text_row(const struct eqml_region *region, const struct eqml_text *text,
	const struct text_run *run, int64_t left, int64_t top, uint16_t y,
	uint16_t *line, uint8_t transparency)
{
	int64_t local_y = (int64_t)y - top;
	int64_t advance, spacing;
	size_t character, place = 0;
	unsigned int pixel_size = text->pixel_size;
	unsigned int cell = text->glyph_width ? text->glyph_width : pixel_size;
	unsigned int source_y, source_y_end, y_index, x;
	uint8_t columns[64];

	if (local_y < 0 || local_y >= pixel_size || run->length == 0)
		return;
	spacing = (cell + 7) / 8;
	advance = cell + spacing;
	/* The glyph rows and columns that this row of pixels samples. */
	if (pixel_size == 7) {
		source_y = (unsigned int)local_y * 8 / 7;
		source_y_end = ((unsigned int)local_y + 1) * 8 / 7;
	} else {
		source_y = ((unsigned int)local_y * 2 + 1) * 8 /
		    (pixel_size * 2);
		source_y_end = source_y + 1;
	}
	for (x = 0; x < cell; x++) {
		if (cell < 8)
			columns[x] = (uint8_t)((1U << (x + 1) * 8 / cell) -
			    (1U << x * 8 / cell));
		else
			columns[x] = (uint8_t)(1U << (x * 2 + 1) * 8 /
			    (cell * 2));
	}
	for (character = 0; character < run->length; character++,
	    left += advance) {
		const uint8_t *glyph;
		unsigned int bits = 0, first = 0, last = cell;
		uint32_t code;

		if (left >= region->x + region->width)
			break;
		code = run_letter(run, &place);
		if (left + cell <= region->x)
			continue;
		glyph = find_glyph(code);
		for (y_index = source_y; y_index < source_y_end; y_index++)
			bits |= glyph[y_index];
		if (bits == 0)
			continue;
		if (left < region->x)
			first = (unsigned int)(region->x - left);
		if (left + cell > region->x + region->width)
			last = (unsigned int)(region->x + region->width - left);
		for (x = first; x < last; x++) {
			uint16_t *pixel;

			if ((bits & columns[x]) == 0)
				continue;
			pixel = &line[(int32_t)left + (int32_t)x];
			*pixel = blend565(*pixel, text->color, transparency);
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
	find_near_items(scene, region, &near);
	for (y = region->y; y < region->y + region->height; y++) {
		const ptrdiff_t cover = covering_item(&near, region, y,
		    y + 1U);
		size_t i;

		if (cover < 0)
			fill565(line + region->x, region->width,
			    scene->background);
		for (i = cover < 0 ? 0 : (size_t)cover; i < near.count; i++) {
			const struct eqml_item *item = near_item(&near, i);

			if (item->kind == EQML_IMAGE) {
				draw_image_row(region, &item->data.image, y, line, item->transparency);
				continue;
			}
			if (item->kind == EQML_RECT) {
				const struct eqml_rect *rect = &item->data.rect;
				int64_t left = rect->x;
				int64_t top = rect->y;
				int64_t right = left + rect->width;
				int64_t bottom = top + rect->height;
				int64_t x;

				if (rect->width == 0 || rect->height == 0 ||
				    (int64_t)y < top || (int64_t)y >= bottom)
					continue;
				if (left < region->x)
					left = region->x;
				if (right > region->x + region->width)
					right = region->x + region->width;
				if (item->transparency == 0) {
					if (right > left)
						fill565(line + left,
						    (size_t)(right - left),
						    rect->color);
					continue;
				}
				for (x = left; x < right; x++)
					line[x] = blend565(line[x], rect->color,
					    item->transparency);
				continue;
			}
			if (item->kind == EQML_TEXT) {
				const struct eqml_text *text = &item->data.text;
				struct text_run run;
				int64_t top = text_top(text);

				if ((int64_t)y < top ||
				    (int64_t)y >= top + text->pixel_size)
					continue;
				/* Format only on rows touched by this glyph. */
				if (prepare_run(scene, text, values, &run) == -1)
					return -1;
				draw_text_row(region, text, &run,
				    text_left(text, &run), top, y, line, item->transparency);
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

/* Limit a draw to the region. Return 0 if nothing stays. */
static int
clip_draw(const struct eqml_region *region, int32_t x, int32_t y,
    uint16_t width, uint16_t height, struct eqml_draw *draw)
{
	int64_t left = x, right = left + width, top = y, bottom = top + height;

	if (left < region->x)
		left = region->x;
	if (right > region->x + region->width)
		right = region->x + region->width;
	if (top < region->y)
		top = region->y;
	if (bottom > region->y + region->height)
		bottom = region->y + region->height;
	if (left >= right || top >= bottom)
		return 0;
	draw->x = (uint16_t)left;
	draw->y = (uint16_t)top;
	draw->width = (uint16_t)(right - left);
	draw->height = (uint16_t)(bottom - top);
	draw->source_x = (uint16_t)(left - x);
	draw->source_y = (uint16_t)(top - y);
	return 1;
}

/* FNV-1a, a hash that needs no table. */
static uint64_t
hash_byte(uint64_t hash, unsigned int byte)
{
	return (hash ^ byte) * 0x100000001b3ULL;
}

static uint64_t
text_key(const struct text_run *run, const struct eqml_text *text)
{
	uint64_t hash = 0xcbf29ce484222325ULL;
	size_t i, place = 0;

	hash = hash_byte(hash, text->pixel_size);
	hash = hash_byte(hash, text->glyph_width);
	for (i = 0; i < run->length; i++) {
		const uint32_t code = run_letter(run, &place);

		hash = hash_byte(hash, code & 0xff);
		hash = hash_byte(hash, code >> 8 & 0xff);
		hash = hash_byte(hash, code >> 16);
	}
	return hash;
}

int
eqml_text_shape(const struct eqml_scene *scene, const int32_t *values,
    const struct eqml_text *text, struct eqml_text_shape *shape)
{
	struct text_run run;

	if (prepare_run(scene, text, values, &run) == -1)
		return -1;
	shape->width = (size_t)text_width(&run, text);
	shape->height = text->pixel_size;
	shape->key = text_key(&run, text);
	return 0;
}

int
eqml_text_mask(const struct eqml_scene *scene, const int32_t *values,
    const struct eqml_text *text, uint16_t *line, size_t line_pixels,
    uint8_t *mask, size_t pitch)
{
	struct eqml_text white = *text;
	struct eqml_region all = { 0, 0, 0, text->pixel_size };
	struct text_run run;
	size_t width, x;
	uint16_t y;

	if (prepare_run(scene, text, values, &run) == -1)
		return -1;
	width = (size_t)text_width(&run, text);
	if (width > line_pixels || width > pitch || width > UINT16_MAX) {
		errno = EINVAL;
		return -1;
	}
	all.width = (uint16_t)width;
	white.color = 0xffff;
	for (y = 0; y < text->pixel_size; y++, mask += pitch) {
		memset(line, 0, width * sizeof(*line));
		draw_text_row(&all, &white, &run, 0, 0, y, line, 0);
		for (x = 0; x < width; x++)
			mask[x] = (uint8_t)line[x];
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
	find_near_items(scene, region, &near);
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
			const struct eqml_rect *rect = &item->data.rect;

			if (item->transparency != 0)
				draw.kind = EQML_PAINT;
			draw.color = rect->color;
			if (!clip_draw(region, rect->x, rect->y, rect->width,
			    rect->height, &draw))
				continue;
		} else if (item->kind == EQML_IMAGE) {
			const struct eqml_image *image = &item->data.image;

			draw.bitmap = image->bitmap;
			draw.kind = image->bitmap->alpha != NULL ||
			    item->transparency != 0 ? EQML_BLEND : EQML_COPY;
			if (!clip_draw(region, image->x, image->y,
			    image->bitmap->width, image->bitmap->height, &draw))
				continue;
		} else if (item->kind == EQML_TEXT) {
			const struct eqml_text *text = &item->data.text;
			struct text_run run;
			int64_t left, width;

			if (prepare_run(scene, text, values, &run) == -1)
				return 0;
			left = text_left(text, &run);
			width = text_width(&run, text);
			if (left < INT32_MIN || left > INT32_MAX ||
			    width > UINT16_MAX)
				return 0;
			draw.kind = EQML_PAINT;
			draw.color = text->color;
			draw.text = text;
			if (!clip_draw(region, (int32_t)left,
			    (int32_t)text_top(text), (uint16_t)width,
			    text->pixel_size, &draw))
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
