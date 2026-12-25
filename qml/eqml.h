/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

#ifndef EQML_H
#define EQML_H

#include <stddef.h>
#include <stdint.h>

#define EQML_SCENE_ABI 6

enum {
	EQML_HCENTER = 1,
	EQML_VCENTER = 2
};

struct eqml_int {
	const char *name;
	int32_t initial;
};

struct eqml_text {
	const char *prefix;
	const char *suffix;
	int32_t binding;
	int32_t x;
	int32_t y;
	uint16_t parent_width;
	uint16_t parent_height;
	uint16_t color;
	uint8_t pixel_size;
	uint8_t anchors;
	uint8_t glyph_width; /* zero selects the square bitmap cell */
	const char *context; /* not NULL: translate the prefix */
	const char *disambiguation;
};

/* The translations of a program, which the SDK makes from the TS files of Qt
 * Linguist. The messages are in the order of the bytes of source, context and
 * disambiguation. A language has a text for each of them, or NULL. */
struct eqml_message {
	const char *context, *source;
	const char *disambiguation; /* or NULL */
};
struct eqml_language {
	const char *name; /* of the TS file, for example "ru" */
	const char *const *texts;
};
struct eqml_translations {
	const struct eqml_message *messages;
	size_t message_count;
	const struct eqml_language *languages;
	size_t language_count;
};

/* Select a language by its name for all scenes, or the source texts with NULL.
 * The program borrows the translations. Return 0, or -1 with errno set if they
 * do not have the language. Use eqml_ui_retranslate() for each running UI. */
int eqml_set_language(const struct eqml_translations *, const char *name);
/* As QCoreApplication::translate(): return the text in the selected language,
 * or the source. A text with an unknown disambiguation is the one without it. */
#if defined(__GNUC__)
__attribute__((format_arg(2)))	/* so that the compiler checks printf() */
#endif
const char *eqml_translate(const char *context, const char *source,
    const char *disambiguation);
/* Take one letter of a UTF-8 string. Return its size in bytes, or 0 for a wrong
 * sequence or a control character. */
size_t eqml_next_letter(const char *, uint32_t *code);

enum eqml_item_kind {
	EQML_TEXT,
	EQML_RECT,
	EQML_IMAGE
};

struct eqml_rect {
	int32_t x;
	int32_t y;
	uint16_t width;
	uint16_t height;
	uint16_t color;
};

/* Packed, row-major RGB565 and optional straight (0..255) alpha.
 * Counts describe the backing arrays in elements. The scene borrows both.
 *
 * An image with at most 256 colors can be packed instead: then pixels is NULL.
 * rows has the offset of each row in packed, and equal rows can share one. A
 * byte c below 128 comes before c + 1 palette indexes, and another one before
 * a single index for c - 126 equal pixels. palette has 256 colors. */
struct eqml_bitmap {
	uint16_t width, height;
	const uint16_t *pixels;
	size_t pixel_count;
	const uint8_t *alpha;
	size_t alpha_count;
	const uint8_t *packed;
	size_t packed_size;
	const uint32_t *rows;
	const uint16_t *palette;
};

struct eqml_image {
	int32_t x, y;
	const struct eqml_bitmap *bitmap;
};

struct eqml_item {
	enum eqml_item_kind kind;
	uint8_t transparency; /* 0 = opaque, 255 = invisible */
	union {
		struct eqml_rect rect;
		struct eqml_text text;
		struct eqml_image image;
	} data;
};

/* Return nonzero for an image whose storage covers its entire extent. */
static inline int
eqml_bitmap_valid(const struct eqml_bitmap *bm)
{
	size_t count;

	if (bm == NULL || bm->width == 0 || bm->height == 0 ||
	    (bm->pixels == NULL && (bm->packed == NULL || bm->rows == NULL ||
	    bm->palette == NULL)))
		return 0;
	count = (size_t)bm->width * bm->height;
	return count <= SIZE_MAX / sizeof(*bm->pixels) &&
	    bm->pixel_count == count &&
	    bm->alpha_count == (bm->alpha == NULL ? 0 : count);
}

/* Read count pixels of a row, from the first one. The part must be in the
 * image. Damaged packed data gives wrong colors, but no access outside it. */
void eqml_bitmap_read(const struct eqml_bitmap *, uint16_t row, uint16_t first,
    uint16_t count, uint16_t *);

struct eqml_program;
struct eqml_region { uint16_t x, y, width, height; };

struct eqml_scene {
	uint16_t width;
	uint16_t height;
	uint16_t background;
	const struct eqml_item *items;
	size_t item_count;
	const struct eqml_int *properties;
	size_t property_count;
	const struct eqml_program *program;
};

/* A row callback borrows pixels until it returns. Return 0 or -1 and set
 * errno on failure. The callback is called once per scene row, in order.
 */
typedef int (*eqml_write_row_fn)(void *, uint16_t, const uint16_t *,
	uint16_t);

/* Render the whole scene into caller-owned line storage. values contains one
 * mutable model value per scene property and is read-only to the renderer.
 * Return 0 on success; otherwise return -1 with errno set. line_pixels must be
 * at least scene->width. No frame-sized pixel buffer is allocated.
 */
int eqml_render(const struct eqml_scene *, const int32_t *values,
	uint16_t *line, size_t line_pixels, eqml_write_row_fn, void *);

/* The callback receives the scene y and region.width pixels at region.x.
 * The scratch line remains full-width. */
int eqml_render_region(const struct eqml_scene *, const int32_t *values,
    const struct eqml_region *, uint16_t *line, size_t line_pixels,
    eqml_write_row_fn, void *);

enum eqml_draw_kind { EQML_FILL, EQML_COPY, EQML_BLEND, EQML_PAINT };

/* One rectangle for a pixel processor. x and y are scene coordinates. */
struct eqml_draw {
	enum eqml_draw_kind kind;
	uint16_t x, y, width, height;
	uint16_t color; /* EQML_FILL and EQML_PAINT */
	uint8_t opacity; /* EQML_BLEND and EQML_PAINT, 255 = opaque */
	/* A copy or a blend has a bitmap. A paint has a text, and paints its
	 * letters, or no source, and paints the full rectangle. The draw starts
	 * at source_* in the bitmap or in the text. */
	const struct eqml_bitmap *bitmap;
	const struct eqml_text *text;
	uint16_t source_x, source_y;
};

/* Describe a region as draws in sequence, which give the picture that
 * eqml_render_region() gives. A copy uses a bitmap without alpha. Return the
 * number of draws, or 0 if the region needs more than the limit or is not
 * correct. */
size_t eqml_compose_region(const struct eqml_scene *, const int32_t *values,
    const struct eqml_region *, struct eqml_draw *, size_t limit);

/* The size of a text in pixels, and a hash of its letters and size to find a
 * mask again. Return 0, or -1 with errno set. */
struct eqml_text_shape { size_t width, height; uint64_t key; };
int eqml_text_shape(const struct eqml_scene *, const int32_t *values,
    const struct eqml_text *, struct eqml_text_shape *);
/* Write a text as a mask: 255 in the letters and 0 around them. line has
 * storage for one row of the text. Return 0, or -1 with errno set. */
int eqml_text_mask(const struct eqml_scene *, const int32_t *values,
    const struct eqml_text *, uint16_t *line, size_t line_pixels,
    uint8_t *mask, size_t pitch);

#endif /* EQML_H */
