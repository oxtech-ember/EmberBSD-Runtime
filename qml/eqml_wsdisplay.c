/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <dev/wscons/wsconsio.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "eqml_input.h"
#include "eqml_wsdisplay.h"

static int
valid_fb(const struct wsdisplay_fbinfo *info,
    const struct wsdisplayio_fbinfo *fbinfo, u_int stride,
    uint16_t expected_width, uint16_t expected_height)
{
	const struct _fbi_rgbmasks *rgb = &fbinfo->fbi_subtype.fbi_rgbmasks;

	return info->depth == 16 && info->width != 0 && info->height != 0 &&
	    info->width <= 4096 && info->height <= 4096 &&
	    (expected_width == 0 || info->width == expected_width) &&
	    (expected_height == 0 || info->height == expected_height) &&
	    stride >= (size_t)info->width * sizeof(uint16_t) &&
	    stride <= SIZE_MAX / info->height &&
	    fbinfo->fbi_width == info->width &&
	    fbinfo->fbi_height == info->height &&
	    fbinfo->fbi_stride == stride && fbinfo->fbi_bitsperpixel == 16 &&
	    fbinfo->fbi_pixeltype == WSFB_RGB && fbinfo->fbi_fboffset == 0 &&
	    fbinfo->fbi_fbsize >= (uint64_t)stride * info->height &&
	    rgb->red_offset == 11 && rgb->red_size == 5 &&
	    rgb->green_offset == 5 && rgb->green_size == 6 &&
	    rgb->blue_offset == 0 && rgb->blue_size == 5 &&
	    rgb->alpha_size == 0;
}

int
eqml_wsdisplay_open(struct eqml_wsdisplay *display, const char *device,
    uint16_t expected_width, uint16_t expected_height)
{
	struct wsdisplay_fbinfo info;
	struct wsdisplayio_fbinfo fbinfo = {0};
	u_int stride, mode;
	int saved_errno;

	if (display == NULL || device == NULL) {
		errno = EINVAL;
		return -1;
	}
	memset(display, 0, sizeof(*display));
	display->fd = -1;
	display->fd = open(device, O_RDWR | O_CLOEXEC);
	if (display->fd == -1)
		return -1;
	if (ioctl(display->fd, WSDISPLAYIO_GINFO, &info) == -1 ||
	    ioctl(display->fd, WSDISPLAYIO_GET_FBINFO, &fbinfo) == -1 ||
	    ioctl(display->fd, WSDISPLAYIO_GMODE, &display->old_mode) == -1 ||
	    ioctl(display->fd, WSDISPLAYIO_LINEBYTES, &stride) == -1)
		goto fail;
	if (!valid_fb(&info, &fbinfo, stride, expected_width, expected_height)) {
		errno = ENOTSUP;
		goto fail;
	}
	display->width = (uint16_t)info.width;
	display->height = (uint16_t)info.height;
	display->stride = stride;
	display->map_size = display->stride * display->height;
	mode = WSDISPLAYIO_MODE_DUMBFB;
	if (ioctl(display->fd, WSDISPLAYIO_SMODE, &mode) == -1)
		goto fail;
	display->mode_changed = 1;
	display->framebuffer = mmap(NULL, display->map_size,
	    PROT_READ | PROT_WRITE, MAP_SHARED, display->fd, 0);
	if (display->framebuffer == MAP_FAILED) {
		display->framebuffer = NULL;
		goto fail;
	}
	return 0;

fail:
	saved_errno = errno;
	(void)eqml_wsdisplay_close(display);
	errno = saved_errno;
	return -1;
}

/* A place for rows: the framebuffer, or a picture with the same layout. */
struct viewport {
	uint8_t *pixels;
	size_t stride;
	uint16_t x, y;
};

static int
present_row(void *cookie, uint16_t y, const uint16_t *pixels, uint16_t width)
{
	const struct viewport *v = cookie;
	uint8_t *row = v->pixels + (size_t)(y + v->y) * v->stride;

	memcpy(row + (size_t)v->x * sizeof(*pixels), pixels, (size_t)width * sizeof(*pixels));
	return 0;
}

/* A region to draw, with the arguments of the caller. */
struct prepared {
	const struct eqml_scene *scene;
	const int32_t *values;
	uint16_t x, y;
	struct eqml_region region;
	uint16_t *line;
	size_t line_pixels;
};

static int
draw_with_cpu(struct eqml_wsdisplay *display, const struct prepared *p)
{
	struct viewport viewport = { display->framebuffer, display->stride,
	    (uint16_t)(p->x + p->region.x), p->y };

	return eqml_render_region(p->scene, p->values, &p->region, p->line,
	    p->line_pixels, present_row, &viewport);
}

#ifdef WSDISPLAYIO_COMPOSE

/* The program asks the kernel, so older headers can build it. */
#ifndef WSCOMPOSE_MASK
#define WSCOMPOSE_BLEND_RGB565 4
#define WSCOMPOSE_MASK 5
#endif

#define MAX_REGIONS 8
#define MAX_DRAWS 256
#define MAX_PIECES 16
#define MAX_MASKS 128
#define SOLID_ROWS 64	/* a higher rectangle needs more operations */
#define MASK_ROWS 256

struct picture {
	const struct eqml_bitmap *bitmap;
	size_t offset;
};

/* The mask of a text or of a round shape that the program drew before. */
struct drawn_mask {
	uint64_t key;
	size_t width, height, offset;
};

/* Memory that the pixel processor can read. The back picture is first. If the
 * scene has rectangles, some rows of a mask that is all opaque follow it, and
 * if it has texts or round shapes, memory for their masks. Then come the images: RGB565 if they
 * are opaque, or ARGB8888. The memory has pieces, and each picture is fully in
 * one of them. */
struct eqml_surface {
	uint8_t *map;
	size_t size;
	uint64_t offset; /* of the memory in the display mapping */
	struct prepared prepared[MAX_REGIONS];
	size_t prepared_count;
	struct wsdisplayio_compose_op ops[WSCOMPOSE_MAX_OPS];
	uint32_t op_count;
	int can_paint; /* the kernel knows the operations with a color */
	size_t solid, masks; /* offsets, or SIZE_MAX */
	size_t mask_size, mask_used;
	struct drawn_mask drawn[MAX_MASKS];
	struct eqml_draw draws[MAX_DRAWS]; /* of the current region */
	size_t drawn_count;
	size_t picture_count;
	struct picture pictures[];
};

static void
drop_surface(struct eqml_wsdisplay *display)
{
	struct eqml_surface *s = display->surface;

	display->surface = NULL;
	if (s == NULL)
		return;
	if (s->map != NULL)
		(void)munmap(s->map, s->size);
	free(s);
}

static const struct eqml_bitmap *
scene_bitmap(const struct eqml_scene *scene, size_t index)
{
	const struct eqml_node *n = &scene->program->nodes[index];

	return n->kind == EQML_NODE_IMAGE ? n->bitmap : NULL;
}

static const struct picture *
find_picture(const struct eqml_surface *s, const struct eqml_bitmap *bitmap)
{
	size_t i;

	for (i = 0; i < s->picture_count; i++)
		if (s->pictures[i].bitmap == bitmap)
			return &s->pictures[i];
	return NULL;
}

static void
upload(uint8_t *to, const struct eqml_bitmap *bitmap)
{
	const uint16_t width = bitmap->width;

	for (uint16_t y = 0; y < bitmap->height; y++) {
		const size_t start = (size_t)y * width;

		if (bitmap->alpha == NULL) {
			eqml_bitmap_read(bitmap, y, 0, width,
			    (uint16_t *)(void *)to + start);
			continue;
		}
		for (uint16_t x = 0; x < width;) {
			uint32_t *argb = (uint32_t *)(void *)to + start + x;
			const uint8_t *alpha = bitmap->alpha + start + x;
			uint16_t part[256];
			const uint16_t n = width - x < 256 ?
			    (uint16_t)(width - x) : 256;

			eqml_bitmap_read(bitmap, y, x, n, part);
			for (size_t i = 0; i < n; i++) {
				const uint32_t p = part[i], r = p >> 11;
				const uint32_t g = p >> 5 & 63U, b = p & 31U;

				argb[i] = (uint32_t)alpha[i] << 24 |
				    (r << 3 | r >> 2) << 16 |
				    (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
			}
			x = (uint16_t)(x + n);
		}
	}
}

/* Take room in the first piece that has enough. Return SIZE_MAX if none has.
 * Images start on a cache line, so that the CPU and the pixel processor never
 * write to the same one. */
static size_t
take_room(size_t *used, size_t bytes, size_t piece)
{
	size_t i;

	if (bytes > piece)
		return SIZE_MAX;
	for (i = 0; i < MAX_PIECES; i++) {
		const size_t start = (used[i] + 63) & ~(size_t)63;

		if (start <= piece && bytes <= piece - start) {
			used[i] = start + bytes;
			return i * piece + start;
		}
	}
	return SIZE_MAX;
}

static int
has_node(const struct eqml_scene *scene, enum eqml_node_kind kind)
{
	size_t i;

	for (i = 0; i < scene->program->node_count; i++)
		if (scene->program->nodes[i].kind == kind)
			return 1;
	return 0;
}

/* Ask the kernel to blend one pixel of the back picture with another one. An
 * older kernel does not know this. */
static int
can_paint(const struct eqml_wsdisplay *display, uint64_t offset)
{
	const uint32_t pitch = (uint32_t)(display->stride / sizeof(uint16_t));
	const struct wsdisplayio_compose_op op = {
		.op = WSCOMPOSE_BLEND_RGB565, .width = 1, .height = 1,
		.src_pitch = pitch, .dst_pitch = pitch, .opacity = 255,
		.src = offset + sizeof(uint16_t), .dst = offset
	};
	struct wsdisplayio_compose request = { .count = 1, .ops = &op };

	return ioctl(display->fd, WSDISPLAYIO_COMPOSE, &request) == 0;
}

int
eqml_wsdisplay_accelerate(struct eqml_wsdisplay *display,
    const struct eqml_scene *scene)
{
	struct wsdisplayio_surface memory = {0};
	struct eqml_surface *s;
	size_t used[MAX_PIECES] = {0};
	size_t i, piece, pieces, planned, size;
	int saved_errno;

	if (display == NULL || display->framebuffer == NULL ||
	    display->surface != NULL || scene == NULL ||
	    scene->program == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (display->stride % sizeof(uint16_t) != 0 ||
	    display->stride / sizeof(uint16_t) > WSCOMPOSE_MAX_PITCH) {
		errno = ENOTSUP;
		return -1;
	}
	if (ioctl(display->fd, WSDISPLAYIO_GET_SURFACE, &memory) == -1)
		return -1;
	if (memory.piece % 64 != 0 || memory.piece > SIZE_MAX / MAX_PIECES ||
	    memory.piece < display->map_size) {
		errno = ENOTSUP;
		return -1;
	}
	piece = (size_t)memory.piece;
	s = calloc(1, sizeof(*s) +
	    scene->program->node_count * sizeof(s->pictures[0]));
	if (s == NULL)
		return -1;
	(void)take_room(used, display->map_size, piece);
	s->solid = s->masks = SIZE_MAX;
	if (has_node(scene, EQML_NODE_RECT))
		s->solid = take_room(used,
		    (size_t)display->width * SOLID_ROWS, piece);
	if (has_node(scene, EQML_NODE_TEXT) ||
	    has_node(scene, EQML_NODE_RECT)) {
		s->mask_size = (size_t)display->width * MASK_ROWS;
		s->masks = take_room(used, s->mask_size, piece);
	}
	for (i = 0; i < scene->program->node_count; i++) {
		const struct eqml_bitmap *bitmap = scene_bitmap(scene, i);
		size_t offset;

		if (!eqml_bitmap_valid(bitmap) ||
		    find_picture(s, bitmap) != NULL)
			continue;
		if (bitmap->pixel_count > SIZE_MAX / sizeof(uint32_t))
			continue;
		offset = take_room(used, bitmap->pixel_count *
		    (bitmap->alpha == NULL ? sizeof(uint16_t) : sizeof(uint32_t)),
		    piece);
		/* The CPU draws the regions with an image that has no room. */
		if (offset == SIZE_MAX)
			continue;
		s->pictures[s->picture_count++] =
		    (struct picture){ .bitmap = bitmap, .offset = offset };
	}
	/* The pieces fill in sequence. With less memory than all images need, the
	 * hardware can still draw those in the first pieces. */
	for (pieces = 0; pieces < MAX_PIECES && used[pieces] != 0;)
		pieces++;
	for (;; pieces--) {
		size = (pieces - 1) * piece + used[pieces - 1];
		memory.size = size;
		if (ioctl(display->fd, WSDISPLAYIO_GET_SURFACE, &memory) == 0)
			break;
		if (errno != ENOMEM || pieces == 1)
			goto fail;
	}
	for (i = 0, planned = s->picture_count, s->picture_count = 0;
	    i < planned; i++)
		if (s->pictures[i].offset < size)
			s->pictures[s->picture_count++] = s->pictures[i];
	s->map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED,
	    display->fd, (off_t)memory.offset);
	if (s->map == MAP_FAILED) {
		s->map = NULL;
		goto fail;
	}
	s->size = size;
	s->offset = memory.offset;
	if (s->solid != SIZE_MAX && s->solid >= size)
		s->solid = SIZE_MAX;
	if (s->masks != SIZE_MAX && s->masks >= size)
		s->masks = SIZE_MAX;
	if (s->solid != SIZE_MAX)
		memset(s->map + s->solid, 255,
		    (size_t)display->width * SOLID_ROWS);
	s->can_paint = can_paint(display, s->offset);
	for (i = 0; i < s->picture_count; i++)
		upload(s->map + s->pictures[i].offset, s->pictures[i].bitmap);
	display->surface = s;
	return 0;

fail:
	saved_errno = errno;
	free(s);
	errno = saved_errno;
	return -1;
}

static int
submit(struct eqml_wsdisplay *display)
{
	struct eqml_surface *s = display->surface;
	struct wsdisplayio_compose request = { .count = s->op_count,
	    .ops = s->ops };

	if (s->op_count == 0)
		return 0;
	s->op_count = 0;
	return ioctl(display->fd, WSDISPLAYIO_COMPOSE, &request);
}

static struct wsdisplayio_compose_op *
next_op(struct eqml_wsdisplay *display)
{
	struct eqml_surface *s = display->surface;

	if (s->op_count == WSCOMPOSE_MAX_OPS && submit(display) == -1)
		return NULL;
	return &s->ops[s->op_count++];
}

/* The size and the key of the mask for a paint. */
static int
draw_shape(const struct prepared *p, const struct eqml_draw *draw,
    struct eqml_text_shape *shape)
{
	if (draw->text != NULL)
		return eqml_text_shape(p->scene, p->values, draw->text, shape);
	/* The keys of the texts are hashes, thus none of them is so small. */
	*shape = (struct eqml_text_shape){ .width = draw->shape_width,
	    .height = draw->shape_height, .key = draw->radius };
	return 0;
}

/* Return nonzero if the hardware has the source of a draw, or can get it. */
static int
can_draw(const struct eqml_surface *s, const struct prepared *p,
    const struct eqml_draw *draw)
{
	struct eqml_text_shape shape;

	if (draw->kind == EQML_FILL)
		return 1;
	if (draw->kind != EQML_PAINT)
		return find_picture(s, draw->bitmap) != NULL &&
		    (draw->kind == EQML_COPY || draw->bitmap->alpha != NULL ||
		    s->can_paint);
	if (!s->can_paint)
		return 0;
	if (draw->text == NULL && draw->radius == 0)
		return s->solid != SIZE_MAX;
	return s->masks != SIZE_MAX && draw_shape(p, draw, &shape) == 0 &&
	    shape.width * shape.height <= s->mask_size;
}

/* Find the mask for a paint, or draw it. If there is no more room, all masks go,
 * after the hardware has used them. */
static int
find_mask(struct eqml_wsdisplay *display, const struct prepared *p,
    const struct eqml_draw *draw, uint32_t *pitch, uint64_t *offset)
{
	struct eqml_surface *s = display->surface;
	struct eqml_text_shape shape;
	size_t i, size;

	if (draw_shape(p, draw, &shape) == -1)
		return -1;
	size = shape.width * shape.height;
	*pitch = (uint32_t)shape.width;
	for (i = 0; i < s->drawn_count; i++)
		if (s->drawn[i].key == shape.key &&
		    s->drawn[i].width == shape.width &&
		    s->drawn[i].height == shape.height) {
			*offset = s->offset + s->drawn[i].offset;
			return 0;
		}
	if (s->drawn_count == MAX_MASKS || size > s->mask_size - s->mask_used) {
		if (submit(display) == -1)
			return -1;
		s->drawn_count = 0;
		s->mask_used = 0;
	}
	*offset = s->offset + s->masks + s->mask_used;
	if (draw->text == NULL)
		eqml_round_mask(draw->shape_width, draw->shape_height,
		    draw->radius, s->map + s->masks + s->mask_used,
		    shape.width);
	else if (eqml_text_mask(p->scene, p->values, draw->text,
	    s->map + s->masks + s->mask_used, shape.width) == -1)
		return -1;
	s->drawn[s->drawn_count++] = (struct drawn_mask){ .key = shape.key,
	    .width = shape.width, .height = shape.height,
	    .offset = s->masks + s->mask_used };
	/* The next mask starts on a cache line of its own. */
	s->mask_used += (size + 63) & ~(size_t)63;
	if (s->mask_used > s->mask_size)
		s->mask_used = s->mask_size;
	return 0;
}

/* Prepare the draws of a region in the back picture. Return 0 if this is not
 * possible with the hardware, and -1 if it failed. */
static int
prepare(struct eqml_wsdisplay *display, const struct prepared *p)
{
	struct eqml_surface *s = display->surface;
	const uint32_t pitch = (uint32_t)(display->stride / sizeof(uint16_t));
	struct eqml_draw *draws = s->draws;
	size_t i, count;

	count = eqml_compose_region(p->scene, p->values, &p->region, draws,
	    MAX_DRAWS);
	for (i = 0; i < count; i++)
		if (!can_draw(s, p, &draws[i]))
			return 0;
	if (count == 0)
		return 0;
	for (i = 0; i < count; i++) {
		const struct eqml_draw *draw = &draws[i];
		struct wsdisplayio_compose_op *next, op = {
			.op = draw->kind == EQML_FILL ? WSCOMPOSE_FILL :
			    draw->kind == EQML_COPY ? WSCOMPOSE_COPY :
			    draw->kind == EQML_PAINT ? WSCOMPOSE_MASK :
			    draw->bitmap->alpha == NULL ?
			    WSCOMPOSE_BLEND_RGB565 : WSCOMPOSE_BLEND,
			.width = draw->width, .height = draw->height,
			.dst_pitch = pitch, .color = draw->color,
			.opacity = draw->opacity,
			.dst = s->offset + ((uint64_t)(p->y + draw->y) * pitch +
			    p->x + draw->x) * sizeof(uint16_t)
		};
		uint32_t left = 0;

		if (draw->bitmap != NULL) {
			op.src_pitch = draw->bitmap->width;
			op.src = s->offset +
			    find_picture(s, draw->bitmap)->offset +
			    ((uint64_t)draw->source_y * draw->bitmap->width +
			    draw->source_x) * (draw->bitmap->alpha == NULL ?
			    sizeof(uint16_t) : sizeof(uint32_t));
		} else if (draw->text != NULL || draw->radius != 0) {
			if (find_mask(display, p, draw, &op.src_pitch,
			    &op.src) == -1)
				return -1;
			op.src += (uint64_t)draw->source_y * op.src_pitch +
			    draw->source_x;
		} else if (draw->kind == EQML_PAINT) {
			op.src_pitch = display->width;
			op.src = s->offset + s->solid;
			if (op.height > SOLID_ROWS) {
				left = op.height - SOLID_ROWS;
				op.height = SOLID_ROWS;
			}
		}
		for (;;) {
			next = next_op(display);
			if (next == NULL)
				return -1;
			*next = op;
			if (left == 0)
				break;
			op.dst += (uint64_t)op.height * pitch * sizeof(uint16_t);
			op.height = left < SOLID_ROWS ? left : SOLID_ROWS;
			left -= op.height;
		}
	}
	return 1;
}

/* Copy the prepared regions to the screen. */
static int
show(struct eqml_wsdisplay *display)
{
	struct eqml_surface *s = display->surface;
	const uint32_t pitch = (uint32_t)(display->stride / sizeof(uint16_t));
	size_t i;

	/* All copies must be in one request, to appear together. */
	if (s->op_count + s->prepared_count > WSCOMPOSE_MAX_OPS &&
	    submit(display) == -1)
		return -1;
	for (i = 0; i < s->prepared_count; i++) {
		const struct prepared *p = &s->prepared[i];
		const uint64_t at = ((uint64_t)(p->y + p->region.y) * pitch +
		    p->x + p->region.x) * sizeof(uint16_t);

		s->ops[s->op_count++] = (struct wsdisplayio_compose_op){
			.op = WSCOMPOSE_COPY, .width = p->region.width,
			.height = p->region.height, .src_pitch = pitch,
			.dst_pitch = pitch, .src = s->offset + at, .dst = at
		};
	}
	return submit(display);
}

/* The hardware failed: stop its use and draw the prepared regions again. */
static int
leave_surface(struct eqml_wsdisplay *display)
{
	struct prepared again[MAX_REGIONS];
	const size_t count = display->surface->prepared_count;
	size_t i;

	memcpy(again, display->surface->prepared, sizeof(again));
	drop_surface(display);
	for (i = 0; i < count; i++)
		if (draw_with_cpu(display, &again[i]) == -1)
			return -1;
	return 0;
}

int
eqml_wsdisplay_flush(struct eqml_wsdisplay *display)
{
	if (display == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (display->surface == NULL || display->surface->prepared_count == 0)
		return 0;
	if (show(display) == -1)
		return leave_surface(display);
	display->surface->prepared_count = 0;
	return 0;
}

static int
present_prepared(struct eqml_wsdisplay *display, const struct prepared *p)
{
	struct eqml_surface *s;
	int result;

	if (p->region.width == 0 || p->region.height == 0 ||
	    p->region.x + p->region.width > p->scene->width ||
	    p->region.y + p->region.height > p->scene->height ||
	    display->surface == NULL)
		return draw_with_cpu(display, p);
	if (display->surface->prepared_count == MAX_REGIONS &&
	    eqml_wsdisplay_flush(display) == -1)
		return -1;
	s = display->surface;
	if (s == NULL)
		return draw_with_cpu(display, p);
	result = prepare(display, p);
	if (result == 0) {
		struct viewport viewport = { s->map, display->stride,
		    (uint16_t)(p->x + p->region.x), p->y };

		if (eqml_render_region(p->scene, p->values, &p->region,
		    p->line, p->line_pixels, present_row, &viewport) == -1)
			return -1;
	}
	s->prepared[s->prepared_count++] = *p;
	return result == -1 ? leave_surface(display) : 0;
}

#else

static void
drop_surface(struct eqml_wsdisplay *display)
{
	(void)display;
}

int
eqml_wsdisplay_accelerate(struct eqml_wsdisplay *display,
    const struct eqml_scene *scene)
{
	(void)display;
	(void)scene;
	errno = ENOTSUP;
	return -1;
}

int
eqml_wsdisplay_flush(struct eqml_wsdisplay *display)
{
	(void)display;
	return 0;
}

static int
present_prepared(struct eqml_wsdisplay *display, const struct prepared *p)
{
	return draw_with_cpu(display, p);
}

#endif

int
eqml_wsdisplay_present_region_at(struct eqml_wsdisplay *display,
    const struct eqml_scene *scene, const int32_t *values, uint16_t x, uint16_t y,
    const struct eqml_region *region, uint16_t *line, size_t line_pixels)
{
	if (display == NULL || display->framebuffer == NULL || scene == NULL || region == NULL ||
	    x > display->width || scene->width > display->width - x ||
	    y > display->height || scene->height > display->height - y || region->x > scene->width) {
		errno = EINVAL;
		return -1;
	}
	const struct prepared p = { .scene = scene, .values = values, .x = x,
	    .y = y, .region = *region, .line = line, .line_pixels = line_pixels };
	return present_prepared(display, &p);
}

int
eqml_wsdisplay_present_at(struct eqml_wsdisplay *display,
    const struct eqml_scene *scene, const int32_t *values, uint16_t x, uint16_t y,
    uint16_t *line, size_t line_pixels)
{
	if (scene == NULL) {
		errno = EINVAL;
		return -1;
	}
	const struct eqml_region full = { 0, 0, scene->width, scene->height };
	if (eqml_wsdisplay_present_region_at(display, scene, values, x, y, &full,
	    line, line_pixels) == -1)
		return -1;
	return eqml_wsdisplay_flush(display);
}

int
eqml_wsdisplay_present(struct eqml_wsdisplay *display,
    const struct eqml_scene *scene, const int32_t *values, uint16_t *line,
    size_t line_pixels)
{
	if (display == NULL || scene == NULL || scene->width != display->width ||
	    scene->height != display->height) {
		errno = EINVAL;
		return -1;
	}
	return eqml_wsdisplay_present_at(display, scene, values, 0, 0, line, line_pixels);
}

int
eqml_wsdisplay_close(struct eqml_wsdisplay *display)
{
	int error = 0;

	if (display == NULL) {
		errno = EINVAL;
		return -1;
	}
	drop_surface(display);
	if (display->framebuffer != NULL &&
	    munmap(display->framebuffer, display->map_size) == -1)
		error = errno;
	if (display->mode_changed && display->fd != -1 &&
	    ioctl(display->fd, WSDISPLAYIO_SMODE, &display->old_mode) == -1 &&
	    error == 0)
		error = errno;
	if (display->fd != -1 && close(display->fd) == -1 && error == 0)
		error = errno;
	display->framebuffer = NULL;
	display->fd = -1;
	display->mode_changed = 0;
	if (error != 0) {
		errno = error;
		return -1;
	}
	return 0;
}
