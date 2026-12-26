/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eqml.h"
#include "eqml_font8x8.h"

#define WIDTH 96
#define HEIGHT 48

struct capture {
	uint16_t pixels[WIDTH * HEIGHT];
	unsigned int rows;
	int fail_at;
};

static int
capture_row(void *cookie, uint16_t y, const uint16_t *pixels, uint16_t width)
{
	struct capture *capture = cookie;

	if ((int)y == capture->fail_at) {
		errno = EIO;
		return -1;
	}
	assert(width == WIDTH && y < HEIGHT);
	memcpy(capture->pixels + (size_t)y * WIDTH, pixels,
	    (size_t)width * sizeof(*pixels));
	capture->rows++;
	return 0;
}

static unsigned int
count_color(const struct capture *capture, unsigned int x0, unsigned int y0,
    unsigned int x1, unsigned int y1, uint16_t color)
{
	unsigned int x, y, count = 0;

	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			if (capture->pixels[y * WIDTH + x] == color)
				count++;
	return count;
}

static int
region_differs(const struct capture *a, const struct capture *b,
    unsigned int x0, unsigned int y0, unsigned int x1, unsigned int y1)
{
	unsigned int x, y;

	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			if (a->pixels[y * WIDTH + x] != b->pixels[y * WIDTH + x])
				return 1;
	return 0;
}

static void
test_bound_text_and_values(void)
{
	static const struct eqml_int properties[] = {
		{ .name = "temperature", .initial = 21 }
	};
	static const struct eqml_item items[] = {
		{ .kind = EQML_TEXT, .data.text = {
			.prefix = "T=", .suffix = " C", .binding = 0,
			.x = 0, .y = 0, .parent_width = WIDTH,
			.parent_height = HEIGHT, .color = 0xffff,
			.pixel_size = 14,
			.anchors = EQML_HCENTER | EQML_VCENTER
		} }
	};
	const struct eqml_scene scene = {
		.width = WIDTH, .height = HEIGHT, .background = 0x1234,
		.items = items, .item_count = 1,
		.properties = properties, .property_count = 1
	};
	struct capture positive = { .fail_at = -1 }, negative = { .fail_at = -1 };
	uint16_t line[WIDTH];
	int32_t value = 21;

	assert(eqml_render(&scene, &value, line, WIDTH, capture_row,
	    &positive) == 0);
	assert(positive.rows == HEIGHT);
	assert(positive.pixels[0] == scene.background);
	assert(count_color(&positive, 0, 0, WIDTH, HEIGHT, 0xffff) > 30);
	assert(count_color(&positive, 0, 0, WIDTH, HEIGHT, scene.background) > 1000);

	value = -8;
	assert(eqml_render(&scene, &value, line, WIDTH, capture_row,
	    &negative) == 0);
	assert(negative.rows == HEIGHT);
	assert(memcmp(positive.pixels, negative.pixels,
	    sizeof(positive.pixels)) != 0);
	/* Centered run width is 94 pixels; the bound number occupies x=33..65. */
	assert(region_differs(&positive, &negative, 32, 0, 66, HEIGHT));
}

static void
test_int32_min(void)
{
	static const struct eqml_int properties[] = {
		{ .name = "n", .initial = INT32_MIN }
	};
	static const struct eqml_item items[] = {
		{ .kind = EQML_TEXT, .data.text = {
			.prefix = "", .suffix = "", .binding = 0,
			.x = 0, .y = 0, .parent_width = WIDTH,
			.parent_height = HEIGHT, .color = 0xffff,
			.pixel_size = 7
		} }
	};
	const struct eqml_scene scene = {
		.width = WIDTH, .height = HEIGHT, .background = 0,
		.items = items, .item_count = 1,
		.properties = properties, .property_count = 1
	};
	struct capture capture = { .fail_at = -1 };
	uint16_t line[WIDTH];
	int32_t value = INT32_MIN;

	assert(eqml_render(&scene, &value, line, WIDTH, capture_row,
	    &capture) == 0);
	assert(count_color(&capture, 0, 0, WIDTH, HEIGHT, 0xffff) > 10);
}

static void
test_errors(void)
{
	static const struct eqml_item items[] = {
		{ .kind = EQML_TEXT, .data.text = {
			.prefix = "ok", .binding = -1, .pixel_size = 7,
			.parent_width = WIDTH, .parent_height = HEIGHT,
			.color = 0xffff
		} }
	};
	const struct eqml_scene scene = {
		.width = WIDTH, .height = HEIGHT, .background = 0,
		.items = items, .item_count = 1
	};
	struct capture capture = { .fail_at = 2 };
	uint16_t line[WIDTH];

	assert(eqml_render(&scene, NULL, line, WIDTH - 1, capture_row,
	    &capture) == -1 && errno == EINVAL);
	assert(eqml_render(&scene, NULL, line, WIDTH, capture_row,
	    &capture) == -1 && errno == EIO);
	assert(capture.rows == 2);
}

struct ascii_capture {
	uint8_t visible[95];
	uint8_t pixels[8][760];
	unsigned int rows;
};

static int
capture_ascii_row(void *cookie, uint16_t y, const uint16_t *pixels,
    uint16_t width)
{
	struct ascii_capture *capture = cookie;
	unsigned int i, x;

	(void)y;
	assert(width == 760);
	for (i = 0; i < 95; i++)
		for (x = i * 8; x < i * 8 + 7; x++) {
			capture->pixels[y][x] = pixels[x] != 0;
			if (pixels[x] != 0)
				capture->visible[i] = 1;
		}
	capture->rows++;
	return 0;
}

static void
test_ascii_font(void)
{
	char printable[96];
	struct eqml_item item = {
		.kind = EQML_TEXT, .data.text = {
			.prefix = printable, .binding = -1, .color = 0xffff,
			.pixel_size = 7, .parent_width = 760, .parent_height = 8
		}
	};
	const struct eqml_scene scene = {
		.width = 760, .height = 8, .background = 0,
		.items = &item, .item_count = 1
	};
	struct ascii_capture capture = {0};
	uint16_t line[760];
	unsigned int i, row;
	int case_differs = 0;

	for (i = 0; i < 95; i++)
		printable[i] = (char)(0x20 + i);
	printable[95] = '\0';
	assert(printable[95] == '\0');
	assert(eqml_render(&scene, NULL, line, 760, capture_ascii_row,
	    &capture) == 0);
	assert(capture.rows == 8);
	for (i = 1; i < 95; i++) {
		if (!capture.visible[i])
			fprintf(stderr, "blank printable ASCII: 0x%02x\n", 0x20 + i);
		assert(capture.visible[i]);
	}
	for (row = 0; row < 8; row++)
		case_differs |= memcmp(
		    &capture.pixels[row][(unsigned int)('A' - 0x20) * 8],
		    &capture.pixels[row][(unsigned int)('a' - 0x20) * 8], 7) != 0;
	assert(case_differs);
}

static void
test_mixed_items_order_and_clipping(void)
{
	static const struct eqml_item items[] = {
		{ .kind = EQML_RECT, .data.rect = {
			.x = -2, .y = -3, .width = 5, .height = 6,
			.color = 0x2222
		} },
		{ .kind = EQML_RECT, .data.rect = {
			.x = WIDTH - 2, .y = HEIGHT - 2, .width = 5, .height = 5,
			.color = 0x3333
		} },
		{ .kind = EQML_RECT, .data.rect = {
			.x = 8, .y = 7, .width = 0, .height = 5,
			.color = 0x4444
		} },
		{ .kind = EQML_RECT, .data.rect = {
			.x = 8, .y = 7, .width = 5, .height = 0,
			.color = 0x5555
		} },
		{ .kind = EQML_RECT, .data.rect = {
			.x = INT32_MAX - 4, .y = 0, .width = UINT16_MAX,
			.height = 2, .color = 0xaaaa
		} },
		{ .kind = EQML_RECT, .data.rect = {
			.x = 30, .y = 10, .width = 8, .height = 8,
			.color = 0x6666
		} },
		{ .kind = EQML_TEXT, .data.text = {
			.prefix = "A", .binding = -1, .x = 30, .y = 10,
			.parent_width = 8, .parent_height = 8,
			.color = 0x7777, .pixel_size = 8
		} },
		{ .kind = EQML_TEXT, .data.text = {
			.prefix = "A", .binding = -1, .x = 50, .y = 10,
			.parent_width = 8, .parent_height = 8,
			.color = 0x8888, .pixel_size = 8
		} },
		{ .kind = EQML_RECT, .data.rect = {
			.x = 50, .y = 10, .width = 8, .height = 8,
			.color = 0x9999
		} },
		{ .kind = EQML_TEXT, .data.text = {
			.prefix = "A", .binding = -1, .x = INT32_MAX, .y = 0,
			.parent_width = 0, .parent_height = 0,
			.color = 0xbbbb, .pixel_size = 8
		} }
	};
	const struct eqml_scene scene = {
		.width = WIDTH, .height = HEIGHT, .background = 0x1111,
		.items = items, .item_count = sizeof(items) / sizeof(items[0])
	};
	struct capture capture = { .fail_at = -1 };
	uint16_t line[WIDTH];

	assert(eqml_render(&scene, NULL, line, WIDTH, capture_row,
	    &capture) == 0);
	assert(count_color(&capture, 0, 0, 3, 3, 0x2222) == 9);
	assert(count_color(&capture, WIDTH - 2, HEIGHT - 2, WIDTH, HEIGHT,
	    0x3333) == 4);
	assert(count_color(&capture, 8, 7, 13, 12, 0x4444) == 0);
	assert(count_color(&capture, 8, 7, 13, 12, 0x5555) == 0);
	assert(count_color(&capture, 0, 0, WIDTH, 2, 0xaaaa) == 0);
	assert(count_color(&capture, 30, 10, 38, 18, 0x7777) > 0);
	assert(count_color(&capture, 30, 10, 38, 18, 0x6666) > 0);
	assert(count_color(&capture, 50, 10, 58, 18, 0x8888) == 0);
	assert(count_color(&capture, 50, 10, 58, 18, 0x9999) == 64);
	assert(count_color(&capture, 0, 0, WIDTH, HEIGHT, 0xbbbb) == 0);
	assert(count_color(&capture, 18, 20, 26, 28, 0x7777) == 0);
}

static void
test_text_center_uses_parent_extent(void)
{
	static const struct eqml_item items[] = {
		{ .kind = EQML_TEXT, .data.text = {
			.prefix = "A", .binding = -1,
			.x = 10, .y = 12, .parent_width = 24,
			.parent_height = 24, .color = 0xffff,
			.pixel_size = 8, .anchors = EQML_HCENTER | EQML_VCENTER
		} },
		{ .kind = EQML_TEXT, .data.text = {
			.prefix = "A", .binding = -1,
			.x = 70, .y = 40, .parent_width = 0,
			.parent_height = 0, .color = 0xeeee,
			.pixel_size = 8, .anchors = EQML_HCENTER | EQML_VCENTER
		} }
	};
	const struct eqml_scene scene = {
		.width = WIDTH, .height = HEIGHT, .background = 0,
		.items = items, .item_count = 2
	};
	struct capture capture = { .fail_at = -1 };
	uint16_t line[WIDTH];

	assert(eqml_render(&scene, NULL, line, WIDTH, capture_row,
	    &capture) == 0);
	assert(count_color(&capture, 18, 20, 26, 28, 0xffff) > 0);
	assert(count_color(&capture, 54, 32, 62, 40, 0xffff) == 0);
	assert(count_color(&capture, 66, 36, 74, 44, 0xeeee) > 0);
}

static void
test_unknown_item_kind(void)
{
	const struct eqml_item item = {
		.kind = (enum eqml_item_kind)99
	};
	const struct eqml_scene scene = {
		.width = WIDTH, .height = HEIGHT, .background = 0,
		.items = &item, .item_count = 1
	};
	struct capture capture = { .fail_at = -1 };
	uint16_t line[WIDTH];

	assert(eqml_render(&scene, NULL, line, WIDTH, capture_row,
	    &capture) == -1 && errno == EINVAL);
	assert(capture.rows == 0);
}

static uint32_t random_state = 1;

static uint32_t
next_random(uint32_t limit)
{
	random_state = random_state * 1103515245U + 12345U;
	return (random_state >> 16) % limit;
}

static uint16_t
blend_reference(uint16_t dst, uint16_t src, unsigned int t)
{
	const unsigned int a = 255 - t;
	const unsigned int r = ((src >> 11) * a + (dst >> 11) * t + 127) / 255;
	const unsigned int g = (((src >> 5) & 63U) * a +
	    ((dst >> 5) & 63U) * t + 127) / 255;
	const unsigned int b = ((src & 31U) * a + (dst & 31U) * t + 127) / 255;

	return (uint16_t)(r << 11 | g << 5 | b);
}

static int
capture_part(void *cookie, uint16_t y, const uint16_t *pixels, uint16_t width)
{
	struct capture *capture = cookie;

	assert(width <= WIDTH && y < HEIGHT);
	memcpy(capture->pixels + (size_t)y * WIDTH, pixels,
	    (size_t)width * sizeof(*pixels));
	capture->rows++;
	return 0;
}

/* Do the draws of a region as a pixel processor does. */
static void
compose_reference(const struct eqml_scene *scene, uint16_t *screen,
    const struct eqml_draw *draws, size_t count)
{
	static uint8_t mask[256 * 256];
	size_t i;
	unsigned int x, y;

	for (i = 0; i < count; i++) {
		const struct eqml_draw *d = &draws[i];

		assert(d->width != 0 && d->height != 0 &&
		    d->x + d->width <= WIDTH && d->y + d->height <= HEIGHT);
		assert((d->kind == EQML_COPY || d->kind == EQML_BLEND) ==
		    (d->bitmap != NULL));
		if (d->bitmap != NULL)
			assert(d->source_x + d->width <= d->bitmap->width &&
			    d->source_y + d->height <= d->bitmap->height &&
			    (d->kind == EQML_BLEND) == (d->opacity != 255 ||
			    d->bitmap->alpha != NULL));
		if (d->radius != 0) {
			assert(d->kind == EQML_PAINT && d->text == NULL &&
			    d->source_x + d->width <= d->shape_width &&
			    d->source_y + d->height <= d->shape_height &&
			    d->shape_width <= 256 && d->shape_height <= 256);
			memset(mask, 7, sizeof(mask));
			eqml_round_mask(d->shape_width, d->shape_height,
			    d->radius, mask, 256);
			assert(d->shape_width == 256 ||
			    mask[d->shape_width] == 7);
		}
		if (d->text != NULL) {
			struct eqml_text_shape shape;

			assert(d->kind == EQML_PAINT && eqml_text_shape(scene,
			    NULL, d->text, &shape) == 0 && shape.width <= 256 &&
			    d->source_x + d->width <= shape.width &&
			    d->source_y + d->height <= shape.height);
			memset(mask, 7, sizeof(mask));
			assert(eqml_text_mask(scene, NULL, d->text, mask,
			    256) == 0);
			assert(shape.width == 256 || mask[shape.width] == 7);
		}
		for (y = 0; y < d->height; y++) {
			for (x = 0; x < d->width; x++) {
				uint16_t *to = &screen[(d->y + y) * WIDTH +
				    d->x + x];
				uint16_t from;
				size_t at;

				if (d->kind == EQML_FILL) {
					*to = d->color;
					continue;
				}
				if (d->kind == EQML_PAINT) {
					const unsigned int a =
					    d->text == NULL && d->radius == 0 ?
					    255 : mask[(d->source_y + y) * 256 +
					    d->source_x + x];

					assert(a == 0 || a == 255 ||
					    d->radius != 0);
					*to = blend_reference(*to, d->color, 255U -
					    (d->opacity * a + 127U) / 255U);
					continue;
				}
				at = (size_t)(d->source_y + y) *
				    d->bitmap->width + d->source_x + x;
				eqml_bitmap_read(d->bitmap,
				    (uint16_t)(d->source_y + y),
				    (uint16_t)(d->source_x + x), 1, &from);
				if (d->kind == EQML_COPY)
					*to = from;
				else
					*to = blend_reference(*to,
					    from, 255U - (d->opacity *
					    (d->bitmap->alpha == NULL ? 255U :
					    d->bitmap->alpha[at]) + 127U) /
					    255U);
			}
		}
	}
}

/* The opacity of a pixel of a rectangle: how many of 16 points are not farther
 * from the center of the nearest corner than the radius. */
static unsigned int
round_reference(const struct eqml_rect *q, int32_t x, int32_t y)
{
	const double side = q->width < q->height ? q->width : q->height;
	double radius = q->radius;
	unsigned int count = 0;

	if (radius > side / 2)
		radius = (double)(int)(side / 2);
	for (int i = 0; i < 16; i++) {
		const double px = x + (i % 4) / 4.0 + 0.125;
		const double py = y + (i / 4) / 4.0 + 0.125;
		const double dx = px < radius ? radius - px :
		    px > q->width - radius ? px - q->width + radius : 0;
		const double dy = py < radius ? radius - py :
		    py > q->height - radius ? py - q->height + radius : 0;

		count += dx * dx + dy * dy <= radius * radius || dx == 0 ||
		    dy == 0;
	}
	return (count * 255 + 8) / 16;
}

/* Pack an image, also with groups that a good compiler would not use. */
static void
pack(struct eqml_bitmap *bm, const uint8_t *indexes, uint8_t *packed,
    uint32_t *rows, const uint16_t *palette)
{
	const size_t width = bm->width;
	size_t size = 0;

	for (size_t y = 0; y < bm->height; y++) {
		const uint8_t *row = indexes + y * width;

		rows[y] = (uint32_t)size;
		for (size_t x = 0; x < width;) {
			size_t n = 1;

			while (x + n < width && row[x + n] == row[x] && n < 129)
				n++;
			if (n > 1) {
				packed[size++] = (uint8_t)(n + 126);
				packed[size++] = row[x];
			} else {
				n = 1 + next_random(4);
				if (n > width - x)
					n = width - x;
				packed[size++] = (uint8_t)(n - 1);
				memcpy(packed + size, row + x, n);
				size += n;
			}
			x += n;
		}
	}
	bm->pixels = NULL;
	bm->packed = packed;
	bm->packed_size = size;
	bm->rows = rows;
	bm->palette = palette;
}

/* Damaged data must not cause an access outside the arrays. */
static void
test_damaged_pack(void)
{
	const uint16_t palette[256] = { 1, 2, 3 };
	struct eqml_bitmap bm = { .width = 300, .height = 1,
	    .pixel_count = 300, .palette = palette };

	assert(!eqml_bitmap_valid(&bm));
	for (unsigned int i = 0; i < 20000; i++) {
		const size_t size = 1 + next_random(8);
		uint8_t *packed = malloc(size);
		uint32_t rows = next_random(12);
		uint16_t *to = malloc(100 * sizeof(*to));

		assert(packed != NULL && to != NULL);
		for (size_t j = 0; j < size; j++)
			packed[j] = (uint8_t)next_random(256);
		bm.packed = packed;
		bm.packed_size = size;
		bm.rows = &rows;
		assert(eqml_bitmap_valid(&bm));
		eqml_bitmap_read(&bm, 0, (uint16_t)next_random(201), 100, to);
		free(packed);
		free(to);
	}
}

/* Compare with a painter that handles one item and one pixel at a time. */
static void
test_random_layers(void)
{
	enum { ITEMS = 90, IMAGE_W = 40, IMAGE_H = 30 };
	static uint16_t pixels[IMAGE_W * IMAGE_H];
	static uint8_t alpha[IMAGE_W * IMAGE_H];
	static uint8_t indexes[IMAGE_W * IMAGE_H], packed[2 * IMAGE_W * IMAGE_H];
	static uint16_t palette[256];
	static uint32_t rows[IMAGE_H];
	struct eqml_bitmap bitmaps[4];
	unsigned int round, composed = 0;
	size_t i;

	for (i = 0; i < 256; i++)
		palette[i] = (uint16_t)next_random(65536);
	for (i = 0; i < IMAGE_W * IMAGE_H; i++) {
		indexes[i] = i != 0 && next_random(3) != 0 ? indexes[i - 1] :
		    (uint8_t)next_random(256);
		pixels[i] = palette[indexes[i]];
		alpha[i] = (uint8_t)next_random(256);
	}
	bitmaps[0] = (struct eqml_bitmap){ .width = IMAGE_W, .height = IMAGE_H,
	    .pixels = pixels, .pixel_count = IMAGE_W * IMAGE_H };
	bitmaps[1] = bitmaps[0];
	bitmaps[1].alpha = alpha;
	bitmaps[1].alpha_count = IMAGE_W * IMAGE_H;
	bitmaps[2] = bitmaps[0];
	pack(&bitmaps[2], indexes, packed, rows, palette);
	bitmaps[3] = bitmaps[2];
	bitmaps[3].alpha = alpha;
	bitmaps[3].alpha_count = IMAGE_W * IMAGE_H;
	for (round = 0; round < 4000; round++) {
		struct eqml_item items[ITEMS];
		struct eqml_region region;
		struct eqml_scene scene = { .width = WIDTH, .height = HEIGHT,
		    .items = items };
		struct capture capture = { .fail_at = -1 };
		/* Unused pixels show a write outside the region. */
		uint16_t line[WIDTH + 2];
		unsigned int x, y;

		/* One call per statement keeps the sequence the same everywhere. */
		scene.background = (uint16_t)next_random(65536);
		/* Many items also use the path without a list. */
		scene.item_count = next_random(round % 8 == 0 ? ITEMS + 1 : 6);
		region.x = (uint16_t)next_random(WIDTH);
		region.y = (uint16_t)next_random(HEIGHT);
		region.width = (uint16_t)(1 + next_random(WIDTH - region.x));
		region.height = (uint16_t)(1 + next_random(HEIGHT - region.y));
		for (i = 0; i < ITEMS; i++) {
			memset(&items[i], 0, sizeof(items[i]));
			items[i].transparency = next_random(3) != 0 ? 0 :
			    (uint8_t)next_random(256);
			if (next_random(3) == 0) {
				items[i].clip.x = (uint16_t)next_random(WIDTH);
				items[i].clip.y = (uint16_t)next_random(HEIGHT);
				items[i].clip.width =
				    (uint16_t)next_random(WIDTH);
				items[i].clip.height =
				    (uint16_t)(1 + next_random(HEIGHT));
			}
			if (next_random(4) == 0) {
				struct eqml_image *image = &items[i].data.image;

				items[i].kind = EQML_IMAGE;
				image->x = (int32_t)next_random(WIDTH) - 20;
				image->y = (int32_t)next_random(HEIGHT) - 15;
				image->bitmap = &bitmaps[next_random(4)];
			} else {
				struct eqml_rect *rect = &items[i].data.rect;

				items[i].kind = EQML_RECT;
				rect->x = (int32_t)next_random(WIDTH) - 30;
				rect->y = (int32_t)next_random(HEIGHT) - 30;
				rect->width = (uint16_t)next_random(2 * WIDTH);
				rect->height = (uint16_t)next_random(2 * HEIGHT);
				rect->color = (uint16_t)next_random(65536);
				if (next_random(2) == 0)
					rect->radius = (uint16_t)next_random(40);
			}
		}
		for (i = 0; i < WIDTH + 2; i++)
			line[i] = 0xa5a5;
		assert(eqml_render_region(&scene, NULL, &region, line + 1,
		    WIDTH, capture_part, &capture) == 0);
		assert(capture.rows == region.height);
		for (x = 0; x < WIDTH + 2; x++)
			assert((x >= region.x + 1U &&
			    x < region.x + region.width + 1U) || line[x] == 0xa5a5);
		for (y = region.y; y < region.y + region.height; y++) {
			for (x = 0; x < region.width; x++) {
				const int32_t px = (int32_t)(region.x + x);
				uint16_t want = scene.background;

				for (i = 0; i < scene.item_count; i++) {
					const struct eqml_rect *q =
					    &items[i].data.rect;
					const struct eqml_image *m =
					    &items[i].data.image;
					unsigned int o = 255U -
					    items[i].transparency;
					const struct eqml_region *c =
					    &items[i].clip;
					size_t at;

					if (c->width != 0 && (px < c->x ||
					    px >= c->x + c->width || y < c->y ||
					    y >= (unsigned int)c->y + c->height))
						continue;
					if (items[i].kind == EQML_RECT) {
						if (px >= q->x && px < q->x + q->width &&
						    (int32_t)y >= q->y &&
						    (int32_t)y < q->y + q->height)
							want = blend_reference(want,
							    q->color, 255U - (o *
							    round_reference(q,
							    px - q->x,
							    (int32_t)y - q->y) +
							    127U) / 255U);
						continue;
					}
					if (px < m->x || px >= m->x + IMAGE_W ||
					    (int32_t)y < m->y ||
					    (int32_t)y >= m->y + IMAGE_H)
						continue;
					at = (size_t)(((int32_t)y - m->y) *
					    IMAGE_W + px - m->x);
					if (m->bitmap->alpha != NULL)
						o = (o * alpha[at] + 127U) / 255U;
					want = blend_reference(want, pixels[at],
					    255U - o);
				}
				assert(capture.pixels[y * WIDTH + x] == want);
			}
		}
		{
			static uint16_t screen[WIDTH * HEIGHT];
			struct eqml_draw draws[32];
			const size_t count = eqml_compose_region(&scene, NULL, &region,
			    draws, 32);

			/* Only a long list of items needs the CPU. */
			assert(count <= 32 && (count != 0 ||
			    scene.item_count > 10));
			for (i = 0; i < WIDTH * HEIGHT; i++)
				screen[i] = 0xa5a5;
			compose_reference(&scene, screen, draws, count);
			composed += count != 0;
			for (y = 0; y < HEIGHT; y++) {
				for (x = 0; x < WIDTH; x++) {
					const int inside = count != 0 &&
					    x >= region.x && y >= region.y &&
					    x < region.x + region.width &&
					    y < region.y + region.height;

					assert(screen[y * WIDTH + x] == (inside ?
					    capture.pixels[y * WIDTH + x -
					    region.x] : 0xa5a5));
				}
			}
		}
	}
	assert(composed > 3500);
}

/* What the pixel processor cannot draw goes to the CPU. */
static void
test_compose_limits(void)
{
	static const uint16_t pixels[4];
	static const uint8_t alpha[4];
	const struct eqml_bitmap opaque = { .width = 2, .height = 2,
	    .pixels = pixels, .pixel_count = 4 };
	const struct eqml_bitmap clear = { .width = 2, .height = 2,
	    .pixels = pixels, .pixel_count = 4, .alpha = alpha, .alpha_count = 4 };
	struct eqml_item items[2] = {
		{ .kind = EQML_IMAGE, .data.image = { 0, 0, &clear } },
		{ .kind = EQML_IMAGE, .data.image = { 1, 1, &clear } }
	};
	const struct eqml_scene scene = { .width = 8, .height = 8,
	    .items = items, .item_count = 2 };
	const struct eqml_region all = { 0, 0, 8, 8 }, corner = { 6, 6, 2, 2 };
	const struct eqml_region outside = { 7, 7, 2, 1 }, empty = { 1, 1, 0, 1 };
	struct eqml_draw draws[3];

	assert(eqml_compose_region(&scene, NULL, &all, draws, 3) == 3);
	assert(eqml_compose_region(&scene, NULL, &all, draws, 2) == 0);
	assert(eqml_compose_region(&scene, NULL, &all, draws, 0) == 0);
	assert(eqml_compose_region(&scene, NULL, &corner, draws, 1) == 1);
	assert(eqml_compose_region(&scene, NULL, &outside, draws, 3) == 0);
	assert(eqml_compose_region(&scene, NULL, &empty, draws, 3) == 0);
	items[0].transparency = 100;
	assert(eqml_compose_region(&scene, NULL, &all, draws, 3) == 3);
	assert(draws[1].kind == EQML_BLEND && draws[1].opacity == 155);
	/* An invisible item needs no draw. */
	items[0].transparency = 255;
	assert(eqml_compose_region(&scene, NULL, &all, draws, 3) == 2);
	items[0].data.image.bitmap = &opaque;
	items[0].transparency = 1;
	assert(eqml_compose_region(&scene, NULL, &all, draws, 3) == 3);
	assert(draws[1].kind == EQML_BLEND && draws[1].opacity == 254);
	items[0] = (struct eqml_item){ .kind = EQML_TEXT, .data.text = {
	    .prefix = "a", .binding = -1, .pixel_size = 8 } };
	assert(eqml_compose_region(&scene, NULL, &all, draws, 3) == 3);
	assert(draws[1].kind == EQML_PAINT &&
	    draws[1].text == &items[0].data.text);
	/* The CPU reports a text that it cannot draw. */
	items[0].data.text.prefix = "\t";
	assert(eqml_compose_region(&scene, NULL, &all, draws, 3) == 0);
	items[0].data.text.prefix = "a";
	items[0].data.text.pixel_size = 100;
	assert(eqml_compose_region(&scene, NULL, &all, draws, 3) == 0);
	items[0].data.text.pixel_size = 16;
	items[0].data.text.glyph_width = 200;
	assert(eqml_compose_region(&scene, NULL, &all, draws, 3) == 0);
}

/* Draw random texts in both ways, and compare the keys of equal texts. */
static void
test_text_masks(void)
{
	static const char *const words[] = { "A", "Hello", "37 %", "",
	    "Two\nlines", "ab ba  aab\n" };
	/* Shades, and empty columns at the sides. */
	static const uint8_t shades[] = { 0x1f, 0x80, 0xa3, 0x70, 0xff, 0x10 };
	static const struct eqml_glyph glyphs[] = {
		{ .code = ' ', .advance = 270 },
		{ .code = '?', .width = 3, .height = 3, .advance = 330,
		    .left = 1, .top = 2 },
		{ .code = 'a', .width = 4, .height = 2, .advance = 300,
		    .top = 5, .offset = 1 }
	};
	static const struct eqml_font font = { .glyphs = glyphs,
	    .glyph_count = 3, .pixels = shades, .line_height = 9 };
	const struct eqml_int properties[] = { { "n", 0 } };
	uint16_t line[256];
	unsigned int round, x, y;

	for (round = 0; round < 3000; round++) {
		const int32_t values[] = { (int32_t)next_random(2000) - 1000 };
		struct eqml_item item = { .kind = EQML_TEXT,
		    .transparency = next_random(2) != 0 ? 0 :
		    (uint8_t)next_random(255) };
		const struct eqml_scene scene = { .width = WIDTH,
		    .height = HEIGHT, .background = (uint16_t)next_random(65536),
		    .items = &item, .item_count = 1, .properties = properties,
		    .property_count = 1 };
		struct capture capture = { .fail_at = -1 };
		struct eqml_text *text = &item.data.text;
		struct eqml_text_shape shape, other;
		struct eqml_region region;
		struct eqml_draw draws[2];
		static uint8_t mask[512 * 1024];
		size_t count;

		text->prefix = words[next_random(6)];
		if (next_random(2) != 0)
			text->layout = (struct eqml_layout){
			    .font = next_random(4) != 0 ? &font : NULL,
			    .width = (uint16_t)next_random(60),
			    .align = (uint8_t)next_random(3),
			    .wrap = (uint8_t)next_random(3),
			    .elide = (uint8_t)next_random(2),
			    .max_lines = (uint8_t)next_random(3) };
		text->binding = next_random(2) != 0 ? 0 : -1;
		text->suffix = "s";
		text->x = (int32_t)next_random(WIDTH) - 20;
		text->y = (int32_t)next_random(HEIGHT) - 10;
		text->pixel_size = (uint8_t)(7 + next_random(18));
		text->glyph_width = (uint8_t)next_random(12);
		text->color = (uint16_t)next_random(65536);
		region.x = (uint16_t)next_random(WIDTH);
		region.y = (uint16_t)next_random(HEIGHT);
		region.width = (uint16_t)(1 + next_random(WIDTH - region.x));
		region.height = (uint16_t)(1 + next_random(HEIGHT - region.y));
		assert(eqml_render_region(&scene, values, &region, line, 256,
		    capture_part, &capture) == 0);
		assert(eqml_text_shape(&scene, values, text, &shape) == 0);
		count = eqml_compose_region(&scene, values, &region, draws, 2);
		assert(count == 1 || count == 2);
		assert(shape.width <= 1024 && shape.height <= 512 && eqml_text_mask(&scene, values,
		    text, mask, 1024) == 0);
		for (y = 0; y < region.height; y++) {
			for (x = 0; x < region.width; x++) {
				const struct eqml_draw *d = &draws[1];
				const unsigned int px = region.x + x;
				const unsigned int py = region.y + y;
				uint16_t want = scene.background;

				if (count == 2 && px >= d->x && py >= d->y &&
				    px < d->x + d->width &&
				    py < d->y + d->height)
					want = blend_reference(want, d->color,
					    255U - (mask[(d->source_y + py -
					    d->y) * 1024 + d->source_x + px -
					    d->x] * d->opacity + 127U) / 255U);
				assert(capture.pixels[py * WIDTH + x] == want);
			}
		}
		text->color = 0;
		text->x++;
		assert(eqml_text_shape(&scene, values, text, &other) == 0 &&
		    other.key == shape.key);
		text->pixel_size++;
		assert(eqml_text_shape(&scene, values, text, &other) == 0 &&
		    other.key != shape.key);
	}
}

/* Report whether a cell of this size samples a set bit at one position. */
static int
glyph_pixel(char c, unsigned int width, unsigned int height, unsigned int x,
    unsigned int y)
{
	const uint8_t *rows = eqml_font8x8[c - 0x20];
	const unsigned int x0 = width < 8 ? x * 8 / width :
	    (x * 2 + 1) * 8 / (width * 2);
	const unsigned int x1 = width < 8 ? (x + 1) * 8 / width : x0 + 1;
	const unsigned int y0 = height < 8 ? y * 8 / height :
	    (y * 2 + 1) * 8 / (height * 2);
	const unsigned int y1 = height < 8 ? (y + 1) * 8 / height : y0 + 1;
	unsigned int i, j;

	for (j = y0; j < y1; j++)
		for (i = x0; i < x1; i++)
			if ((rows[j] >> i & 1U) != 0)
				return 1;
	return 0;
}

/* Compare each pixel of scaled, clipped text with the font cells. */
static void
test_random_text(void)
{
	unsigned int round;

	for (round = 0; round < 4000; round++) {
		char string[9] = "";
		struct eqml_item item = { .kind = EQML_TEXT };
		struct eqml_text *text = &item.data.text;
		const struct eqml_scene scene = { .width = WIDTH,
		    .height = HEIGHT, .background = 0x1234, .items = &item,
		    .item_count = 1 };
		struct eqml_region region;
		struct capture capture = { .fail_at = -1 };
		uint16_t line[WIDTH];
		unsigned int cell, i, length, x, y;

		length = next_random(sizeof(string));
		for (i = 0; i < length; i++)
			string[i] = (char)(0x20 + next_random(95));
		text->prefix = string;
		text->binding = -1;
		text->x = (int32_t)next_random(2 * WIDTH) - WIDTH;
		text->y = (int32_t)next_random(2 * HEIGHT) - HEIGHT;
		text->color = (uint16_t)next_random(65536);
		text->pixel_size = (uint8_t)(7 + next_random(58));
		if (next_random(2) != 0)
			text->glyph_width = (uint8_t)(1 + next_random(64));
		item.transparency = next_random(2) != 0 ? 0 :
		    (uint8_t)next_random(256);
		region.x = (uint16_t)next_random(WIDTH);
		region.y = (uint16_t)next_random(HEIGHT);
		region.width = (uint16_t)(1 + next_random(WIDTH - region.x));
		region.height = (uint16_t)(1 + next_random(HEIGHT - region.y));
		cell = text->glyph_width != 0 ? text->glyph_width :
		    text->pixel_size;
		assert(eqml_render_region(&scene, NULL, &region, line, WIDTH,
		    capture_part, &capture) == 0);
		for (y = region.y; y < region.y + region.height; y++) {
			for (x = 0; x < region.width; x++) {
				const int32_t px = (int32_t)(region.x + x) -
				    text->x;
				const int32_t py = (int32_t)y - text->y;
				const unsigned int step = cell + (cell + 7) / 8;
				uint16_t want = scene.background;

				if (px >= 0 && py >= 0 && py < text->pixel_size &&
				    (unsigned int)px / step < length &&
				    (unsigned int)px % step < cell &&
				    glyph_pixel(string[(unsigned int)px / step],
				    cell, text->pixel_size,
				    (unsigned int)px % step, (unsigned int)py))
					want = blend_reference(want, text->color,
					    item.transparency);
				assert(capture.pixels[y * WIDTH + x] == want);
			}
		}
	}
}

int
main(void)
{
	test_bound_text_and_values();
	test_int32_min();
	test_errors();
	test_ascii_font();
	test_mixed_items_order_and_clipping();
	test_text_center_uses_parent_extent();
	test_unknown_item_kind();
	test_random_layers();
	test_damaged_pack();
	test_compose_limits();
	test_text_masks();
	test_random_text();
	puts("eqml renderer: 12 tests passed");
	return 0;
}
