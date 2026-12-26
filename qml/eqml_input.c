/* SPDX-License-Identifier: BSD-2-Clause */
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "eqml_input.h"

#define TEXT_LIMIT 4096	/* of the renderer */
#define HOLD_MS 800U
#define DOUBLE_MS 400U
#define DRAG_DISTANCE 10
#define NODE_LIMIT 2048
#define STRING_LIMIT 1024
#define FRAME_MS 16U
/* As in Qt: pixels per second, and the same per second. */
#define FLICK_LIMIT 2500
#define FLICK_SLOWS 1500
#define FLICK_LEAST 60
#define SAMPLES 5
#define DAMAGE_LIMIT 8
#define DAMAGE_SLACK 2048 /* pixels, about the cost of one more region */

/* What a node shows on the screen. */
struct picture {
	int32_t x, y, width, height;
	struct eqml_region clip;
	uint16_t color;
	uint8_t transparency;	/* 255: nothing */
};

struct placement {
	const struct eqml_bitmap *bitmap;
	int32_t x, y, width, height;
	int32_t local_x, local_y;
	int32_t scroll;		/* of a flickable */
	/* The sums of the children of a column or a row. */
	int32_t length, across, count;
	/* The part of the scene that shows this node. */
	struct eqml_region clip;
	struct picture shown;
	/* A label in the language of the user and its size. The height is zero
	 * before the next measurement. */
	const char *text;
	const char *label;	/* from eqml_ui_set_label(), or NULL */
	uint16_t text_width, text_height;
	uint16_t own_width, own_height, color;
	uint32_t placed;	/* the frame of the position */
	uint16_t below;		/* nodes after this one that are in it, or 0 */
	uint8_t transparency, hidden, visible, visiting;
	uint8_t asleep;		/* hidden, and nothing of it is on the screen */
	uint8_t local_transparency;
	uint8_t changed, text_set;
};

/* The text of a slot. NULL is an empty one. */
struct slot {
	char *text;
	size_t room;
};

struct animation {
	struct animation *next;
	int32_t *coordinate;
	int32_t from, to;
	uint32_t duration;
	enum eqml_easing easing;
	uint64_t start;
};

struct eqml_ui {
	const struct eqml_program *program;
	struct eqml_scene frame;
	struct eqml_region damage[DAMAGE_LIMIT];
	size_t damage_count;
	struct eqml_item *items;
	struct placement *places;
	struct slot *strings;
	void (*logger)(void *, const char *);
	void *cookie;
	void (*signal_handler)(void *, const char *);
	void *signal_cookie;
	int32_t *ints;
	const int32_t *arguments;
	size_t argument_count;
	unsigned int uses;	/* what changed since the last update() */
	/* The frame or the layout is older than the last change. */
	uint32_t frame_number;
	uint8_t stale, layout_stale, updating, created;
	int32_t drag_distance;
	/* A flickable under the finger, one that glides, and its last places. */
	int flick, flicking, glide;
	int32_t glide_from, speed;
	uint64_t glide_start;
	struct { int32_t y; uint64_t at; } samples[SAMPLES];
	unsigned int sample_count;
	int grab, hover, last_click, inside, held, hold_done, doubled, dragging, moved;
	uint32_t button, modifiers, last_button;
	uint64_t down_time, last_time;
	struct eqml_point down, pointer, last_point, drag_origin, drag_start;
	unsigned int notifying;
	uint8_t pointer_present, recheck_pointer;
	uint64_t now;
	struct animation *animations;
	uint64_t track_start;
	uint8_t tracks_started, tracks_done;
};

static int
invalid(void)
{
	errno = EINVAL;
	return -1;
}

static int32_t
narrow(int64_t x)
{
	if (x > INT32_MAX)
		return INT32_MAX;
	if (x < INT32_MIN)
		return INT32_MIN;
	return (int32_t)x;
}

static int
valid_index(const struct eqml_ui *ui, int index)
{
	return index >= 0 && (size_t)index < ui->program->node_count;
}

/* The compiler can remove a memset() before free(). */
static void
wipe(volatile char *text, size_t size)
{
	while (size-- > 0)
		*text++ = 0;
}

static int
check_text(const char *src, size_t limit, size_t *length)
{
	size_t i = 0;
	if (src == NULL)
		return invalid();
	while (i < limit && src[i] != 0) {
		uint32_t code;
		const size_t size = eqml_next_letter(src + i, &code);

		if (size == 0) {
			errno = EILSEQ;
			return -1;
		}
		i += size;
	}
	if (i >= limit) {
		errno = E2BIG;
		return -1;
	}
	*length = i;
	return 0;
}

static int
copy_text(char *dest, const char *src)
{
	size_t length;

	if (check_text(src, EQML_STRING_CAP, &length) == -1)
		return -1;
	if (dest == NULL)
		return 0;
	/* Nothing stays of a longer text, which can be a password. */
	memmove(dest, src, length + 1);
	memset(dest + length + 1, 0, EQML_STRING_CAP - length - 1);
	return 0;
}

static const char *
slot_text(const struct eqml_ui *ui, size_t slot)
{
	return ui->strings[slot].text != NULL ? ui->strings[slot].text : "";
}

/* Copy a text into a slot. Nothing stays of the old one, which can be a
 * password. The new text can be a part of the old one. */
static int
fill_slot(struct slot *slot, const char *text)
{
	size_t length;

	if (check_text(text, TEXT_LIMIT, &length) == -1)
		return -1;
	if (length < slot->room) {
		memmove(slot->text, text, length + 1);
		memset(slot->text + length + 1, 0, slot->room - length - 1);
	} else {
		const size_t room = (length + 32) & ~(size_t)31;
		char *copy = calloc(1, room);

		if (copy == NULL)
			return -1;
		memcpy(copy, text, length);
		if (slot->text != NULL)
			wipe(slot->text, slot->room);
		free(slot->text);
		*slot = (struct slot){ copy, room };
	}
	return 0;
}

/* A wrong or too long translation does not stop the UI: show the source. */
static const char *
initial_text(const struct eqml_node *node)
{
	const char *text;
	size_t length;

	if (node->context == NULL)
		return node->text != NULL ? node->text : "";
	text = eqml_translate(node->context, node->text, node->disambiguation);
	return check_text(text, TEXT_LIMIT, &length) == 0 ? text : node->text;
}

static const char *
label(const struct eqml_ui *ui, size_t index)
{
	const struct eqml_node *node = &ui->program->nodes[index];

	if (ui->places[index].label != NULL)
		return ui->places[index].label;
	if (node->text_slot >= 0)
		return slot_text(ui, (size_t)node->text_slot);
	return initial_text(node);
}

static struct eqml_text
node_text(const struct eqml_ui *ui, size_t index)
{
	const struct eqml_node *n = &ui->program->nodes[index];
	const struct placement *p = &ui->places[index];

	struct eqml_layout layout = n->layout;

	/* A binding can change the width. */
	if (p->own_width != n->width)
		layout.width = p->own_width;
	return (struct eqml_text){ .binding = -1, .x = p->x, .y = p->y,
	    .prefix = p->text, .pixel_size = n->pixel_size,
	    .glyph_width = (uint8_t)((n->pixel_size + 1) / 2),
	    .color = p->color, .layout = layout,
	    .shape_width = p->text_width, .shape_height = p->text_height };
}

/* The labels change much less often than their places. */
static int
measure_text(struct eqml_ui *ui, size_t index)
{
	struct placement *p = &ui->places[index];
	struct eqml_text_shape shape;
	struct eqml_text text;

	if (p->text_height != 0)
		return 0;
	p->text = label(ui, index);
	text = node_text(ui, index);
	if (eqml_text_shape(NULL, NULL, &text, &shape) == -1)
		return -1;
	p->text_width = (uint16_t)shape.width;
	p->text_height = (uint16_t)shape.height;
	return 0;
}

static int
is_positioner(enum eqml_node_kind kind)
{
	return kind == EQML_NODE_COLUMN || kind == EQML_NODE_ROW ||
	    kind == EQML_NODE_GRID;
}

/* As in Qt, a child without a size takes no place. */
static int
takes_place(const struct placement *p)
{
	return !p->hidden && p->width > 0 && p->height > 0;
}

/* Find the size of a grid, and with "put" also the places in it. */
static void
lay_grid(struct eqml_ui *ui, size_t grid, int put)
{
	const struct eqml_node *nodes = ui->program->nodes;
	const size_t columns = nodes[grid].columns;
	const int64_t spacing = nodes[grid].spacing;
	const size_t end = ui->places[grid].below != 0 ?
	    grid + ui->places[grid].below + 1 : ui->program->node_count;
	int32_t widths[EQML_GRID_COLUMNS] = { 0 }, high = 0;
	int64_t x = 0, y = 0;
	size_t count = 0, i;

	for (i = grid + 1; i < end; i++) {
		const struct placement *p = &ui->places[i];

		if (nodes[i].parent != (int)grid || !takes_place(p))
			continue;
		if (p->width > widths[count % columns])
			widths[count % columns] = p->width;
		count++;
	}
	/* Qt counts one empty column after a row that is not full. */
	for (i = 0; i < columns && i <= count && count != 0; i++)
		x += widths[i] + (i != 0 ? spacing : 0);
	ui->places[grid].width = narrow(x);
	for (x = 0, count = 0, i = grid + 1; i < end; i++) {
		struct placement *p = &ui->places[i];

		if (nodes[i].parent != (int)grid || !takes_place(p))
			continue;
		if (count != 0 && count % columns == 0) {
			y += high + spacing;
			x = high = 0;
		}
		if (put) {
			p->local_x = narrow(x);
			p->local_y = narrow(y);
		}
		if (p->height > high)
			high = p->height;
		x += widths[count++ % columns] + spacing;
	}
	ui->places[grid].height = narrow(y + high);
}

static int32_t
content_height(const struct eqml_ui *ui, size_t flickable)
{
	const struct eqml_node *n = &ui->program->nodes[flickable];

	return narrow((int64_t)n->content_height +
	    (n->content >= 0 ? ui->places[n->content].height : 0));
}

/* Find the sizes from the children to the parents, and then the places in the
 * columns and rows. As in Qt, a child without a size takes no place. */
static int
lay_out(struct eqml_ui *ui)
{
	const struct eqml_node *nodes = ui->program->nodes;
	size_t i;

	for (i = 0; i < ui->program->node_count; i++)
		if (is_positioner(nodes[i].kind))
			ui->places[i].length = ui->places[i].across =
			    ui->places[i].count = 0;
	for (i = ui->program->node_count; i-- > 0;) {
		const struct eqml_node *n = &nodes[i];
		struct placement *p = &ui->places[i];
		struct placement *parent = NULL;
		int row;

		p->width = p->own_width;
		p->height = p->own_height;
		if (n->kind == EQML_NODE_TEXT) {
			if (measure_text(ui, i) == -1)
				return -1;
			if (p->width == 0)
				p->width = p->text_width;
			if (p->height == 0)
				p->height = p->text_height;
		} else if (n->kind == EQML_NODE_GRID) {
			lay_grid(ui, i, 0);
		} else if (is_positioner(n->kind)) {
			row = n->kind == EQML_NODE_ROW;
			if (p->count > 1)
				p->length = narrow(p->length +
				    (int64_t)(p->count - 1) * n->spacing);
			p->width = row ? p->length : p->across;
			p->height = row ? p->across : p->length;
		}
		if (n->parent >= 0)
			parent = &ui->places[n->parent];
		if (parent == NULL || !is_positioner(nodes[n->parent].kind) ||
		    !takes_place(p))
			continue;
		row = nodes[n->parent].kind == EQML_NODE_ROW;
		parent->count++;
		parent->length = narrow((int64_t)parent->length +
		    (row ? p->width : p->height));
		if ((row ? p->height : p->width) > parent->across)
			parent->across = row ? p->height : p->width;
	}
	for (i = 0; i < ui->program->node_count; i++) {
		struct placement *p = &ui->places[i];
		const int32_t height = nodes[i].kind == EQML_NODE_FLICKABLE ?
		    content_height(ui, i) : 0;

		/* From here, length is the place of the next child, and for a
		 * flickable the height that its scroll bar knows. */
		if (p->length != height && nodes[i].kind == EQML_NODE_FLICKABLE)
			ui->uses |= EQML_USES_SCROLL;
		p->length = height;
	}
	for (i = 1; i < ui->program->node_count; i++) {
		const struct eqml_node *parent = &nodes[nodes[i].parent];
		struct placement *p = &ui->places[i];
		struct placement *at = &ui->places[nodes[i].parent];
		const int row = parent->kind == EQML_NODE_ROW;

		if (ui->program->nodes[i].kind == EQML_NODE_GRID)
			lay_grid(ui, i, 1);
		if (!is_positioner(parent->kind) ||
		    parent->kind == EQML_NODE_GRID || !takes_place(p))
			continue;
		*(row ? &p->local_x : &p->local_y) = at->length;
		at->length = narrow((int64_t)at->length + parent->spacing +
		    (row ? p->width : p->height));
	}
	ui->layout_stale = 0;
	ui->uses |= EQML_USES_GEOMETRY;
	return 0;
}

/* The place of the content at its end. */
static int32_t
last_scroll(const struct eqml_ui *ui, size_t flickable)
{
	const int32_t more = content_height(ui, flickable) -
	    ui->places[flickable].height;

	return more > 0 ? more : 0;
}

/* The common part of a node and the part of the scene that shows it. */
static struct eqml_region
clip_to(const struct placement *p)
{
	const struct eqml_region *c = &p->clip;
	int64_t left = p->x, top = p->y;
	int64_t right = left + p->width, bottom = top + p->height;

	if (left < c->x)
		left = c->x;
	if (top < c->y)
		top = c->y;
	if (right > c->x + c->width)
		right = c->x + c->width;
	if (bottom > c->y + c->height)
		bottom = c->y + c->height;
	if (left >= right || top >= bottom)
		return (struct eqml_region){ 0, 0, 0, 0 };
	return (struct eqml_region){ (uint16_t)left, (uint16_t)top,
	    (uint16_t)(right - left), (uint16_t)(bottom - top) };
}

static int
place(struct eqml_ui *ui, size_t index)
{
	const struct eqml_node *node = &ui->program->nodes[index];
	struct placement *p = &ui->places[index];
	const struct placement *parent = NULL;
	int64_t x = p->local_x, y = p->local_y;
	unsigned int opacity = 255;
	unsigned int transparency = p->local_transparency;

	if (p->placed == ui->frame_number)
		return 0;
	if (p->visiting)
		return invalid();
	p->visiting = 1;
	p->visible = !p->hidden;
	p->clip = (struct eqml_region){ 0, 0, ui->frame.width,
		ui->frame.height };
	if (node->kind == EQML_NODE_FLICKABLE &&
	    p->scroll > last_scroll(ui, index)) {
		p->scroll = last_scroll(ui, index);
		ui->uses |= EQML_USES_SCROLL;
	}
	if (node->parent >= 0) {
		if (place(ui, (size_t)node->parent) == -1)
			return -1;
		parent = &ui->places[node->parent];
		x += parent->x;
		y += (int64_t)parent->y - parent->scroll;
		p->clip = ui->program->nodes[node->parent].clip ?
		    clip_to(parent) : parent->clip;
		if (node->anchors & EQML_HCENTER)
			x += (parent->width - p->width) / 2;
		if (node->anchors & EQML_VCENTER)
			y += (parent->height - p->height) / 2;
		p->visible = p->visible && parent->visible;
		opacity = 255U - parent->transparency;
	}
	if (node->bottom_edge != EQML_EDGE_NONE) {
		const struct placement *target;
		if (place(ui, (size_t)node->bottom_target) == -1)
			return -1;
		target = &ui->places[node->bottom_target];
		y = (int64_t)target->y - node->bottom_margin - p->height;
		if (node->bottom_edge == EQML_EDGE_BOTTOM)
			y += target->height;
	}
	if (node->opacity_area >= 0 && ui->grab == node->opacity_area && ui->inside)
		transparency = node->pressed_transparency;
	opacity = (opacity * (255U - transparency) + 127U) / 255U;
	p->transparency = p->visible ? (uint8_t)(255U - opacity) : 255;
	p->x = narrow(x);
	p->y = narrow(y);
	p->placed = ui->frame_number;
	p->visiting = 0;
	return 0;
}

static uint32_t
region_area(const struct eqml_region *r)
{
	return (uint32_t)r->width * r->height;
}

static struct eqml_region
region_union(const struct eqml_region *a, const struct eqml_region *b)
{
	const int x = a->x < b->x ? a->x : b->x, y = a->y < b->y ? a->y : b->y;
	const int ar = a->x + a->width, br = b->x + b->width;
	const int ab = a->y + a->height, bb = b->y + b->height;

	return (struct eqml_region){ (uint16_t)x, (uint16_t)y,
	    (uint16_t)((ar > br ? ar : br) - x), (uint16_t)((ab > bb ? ab : bb) - y) };
}

/*
 * Add a region to the list. Join it with a listed one where that paints few
 * additional pixels, or with the best one when the list is full.
 */
static void
include_region(struct eqml_ui *ui, struct eqml_region region)
{
	for (;;) {
		size_t i, best = 0;
		int64_t best_cost = INT64_MAX;

		for (i = 0; i < ui->damage_count; i++) {
			const struct eqml_region *d = &ui->damage[i];
			const struct eqml_region both = region_union(d, &region);
			const int64_t cost = (int64_t)region_area(&both) -
			    region_area(d) - region_area(&region);

			if (cost < best_cost) {
				best_cost = cost;
				best = i;
			}
		}
		if (best_cost > DAMAGE_SLACK && ui->damage_count < DAMAGE_LIMIT) {
			ui->damage[ui->damage_count++] = region;
			return;
		}
		region = region_union(&ui->damage[best], &region);
		ui->damage[best] = ui->damage[--ui->damage_count];
	}
}

static void
full_damage(struct eqml_ui *ui)
{
	ui->damage[0] = (struct eqml_region){ 0, 0, ui->frame.width,
		ui->frame.height };
	ui->damage_count = 1;
}

static void
damage_picture(struct eqml_ui *ui, const struct picture *p)
{
	int64_t left = p->x, top = p->y;
	int64_t right = left + p->width, bottom = top + p->height;

	if (p->transparency == 255)
		return;
	if (left < p->clip.x)
		left = p->clip.x;
	if (top < p->clip.y)
		top = p->clip.y;
	if (right > p->clip.x + p->clip.width)
		right = p->clip.x + p->clip.width;
	if (bottom > p->clip.y + p->clip.height)
		bottom = p->clip.y + p->clip.height;
	if (left < right && top < bottom)
		include_region(ui, (struct eqml_region){ (uint16_t)left,
		    (uint16_t)top, (uint16_t)(right - left),
		    (uint16_t)(bottom - top) });
}

static int
same_region(const struct eqml_region *a, const struct eqml_region *b)
{
	return a->x == b->x && a->y == b->y && a->width == b->width &&
	    a->height == b->height;
}

/* Remember what a node shows now, and what the screen needs for it. */
static void
track_picture(struct eqml_ui *ui, struct placement *p, int visual)
{
	struct picture now = { .x = p->x, .y = p->y, .width = p->width,
	    .height = p->height, .clip = p->clip, .color = p->color,
	    .transparency = visual && p->clip.width != 0 ? p->transparency :
	    255 };
	struct picture *old = &p->shown;

	/* The letters can be wider or lower than the box. */
	if (visual && p->text_height != 0) {
		now.width = p->text_width;
		now.height = p->text_height;
	}
	if (now.transparency == 255 && old->transparency == 255)
		return;
	if (!p->changed && old->x == now.x && old->y == now.y &&
	    old->width == now.width && old->height == now.height &&
	    old->color == now.color && old->transparency == now.transparency &&
	    same_region(&old->clip, &now.clip))
		return;
	damage_picture(ui, old);
	damage_picture(ui, &now);
	*old = now;
}

static int
build_frame(struct eqml_ui *ui)
{
	const struct eqml_region all = { 0, 0, ui->frame.width,
		ui->frame.height };
	size_t i, count = 0;

	if (ui->layout_stale && lay_out(ui) == -1)
		goto fail;
	ui->frame_number++;
	for (i = 0; i < ui->program->node_count; i++) {
		const struct eqml_node *n = &ui->program->nodes[i];
		struct placement *p = &ui->places[i];
		const int visual = n->kind == EQML_NODE_RECT ||
		    n->kind == EQML_NODE_TEXT || n->kind == EQML_NODE_IMAGE;
		struct eqml_item *item;

		/* Most pages of a program are hidden. */
		if (p->hidden && p->asleep) {
			i += p->below;
			continue;
		}
		p->asleep = p->hidden;
		if (place(ui, i) == -1)
			goto fail;
		track_picture(ui, p, visual);
		p->changed = 0;
		if (!visual || p->shown.transparency == 255)
			continue;
		item = &ui->items[count++];
		item->transparency = p->transparency;
		item->clip = same_region(&p->clip, &all) ?
		    (struct eqml_region){ 0, 0, 0, 0 } : p->clip;
		if (n->kind == EQML_NODE_RECT) {
			item->kind = EQML_RECT;
			item->data.rect = (struct eqml_rect){ .x = p->x,
			    .y = p->y, .width = (uint16_t)p->width,
			    .height = (uint16_t)p->height, .color = p->color,
			    .radius = n->radius };
		} else if (n->kind == EQML_NODE_IMAGE) {
			item->kind = EQML_IMAGE;
			item->data.image = (struct eqml_image){ .x = p->x,
			    .y = p->y, .bitmap = p->bitmap };
		} else {
			item->kind = EQML_TEXT;
			item->data.text = node_text(ui, i);
		}
	}
	ui->frame.item_count = count;
	ui->stale = 0;
	return 0;
fail:
	for (i = 0; i < ui->program->node_count; i++)
		ui->places[i].visiting = 0;
	full_damage(ui);
	return -1;
}

static void
stop_flick(struct eqml_ui *ui)
{
	ui->flick = ui->glide = -1;
	ui->flicking = 0;
}

/* The finger has no more to do with a node that nobody sees. */
static void
leave_hidden(struct eqml_ui *ui)
{
	const struct placement *places = ui->places;

	/* A touch-only area loses its implicit hover along with visibility. */
	if (ui->hover >= 0 && !places[ui->hover].visible &&
	    !ui->program->nodes[ui->hover].hover)
		ui->hover = -1;
	if (ui->last_click >= 0 && !places[ui->last_click].visible)
		ui->last_click = -1;
	if ((ui->flick >= 0 && !places[ui->flick].visible) ||
	    (ui->glide >= 0 && !places[ui->glide].visible))
		stop_flick(ui);
	if (ui->grab >= 0 && !places[ui->grab].visible) {
		ui->grab = -1;
		ui->button = 0;
		ui->inside = ui->held = 0;
		/* A visible sibling may bind its opacity to the old grab. */
		ui->uses |= EQML_USES_PRESS;
		ui->stale = 1;
	}
}

/* Compute the bindings and the places after a change. */
static int
settle(struct eqml_ui *ui)
{
	/* A binding asks about the scene: it gets the places, and the bindings that
	 * depend on this follow after update(). */
	if (ui->updating) {
		if (ui->stale) {
			if (build_frame(ui) == -1)
				return -1;
			leave_hidden(ui);
		}
		return 0;
	}
	/* A binding can move the content of a flickable, and the bar follows. As in
	 * Qt, bindings that need their own result get a message and stop. */
	for (int step = 0; step < 8 && (ui->uses != 0 || ui->stale); step++) {
		const unsigned int uses = ui->uses;

		ui->uses = 0;
		if (uses != 0 && ui->program->update != NULL) {
			int status;

			ui->updating = 1;
			status = ui->program->update(ui, uses);
			ui->updating = 0;
			if (status == -1) {
				ui->uses |= uses;
				return -1;
			}
		}
		if (ui->stale) {
			if (build_frame(ui) == -1)
				return -1;
			leave_hidden(ui);
		}
	}
	if (ui->uses != 0) {
		ui->uses = 0;
		eqml_ui_log(ui, "Binding loop detected");
	}
	return 0;
}

static void
move_nodes(struct eqml_ui *ui)
{
	ui->stale = 1;
}

static void
resize_nodes(struct eqml_ui *ui)
{
	ui->stale = ui->layout_stale = 1;
}

const struct eqml_scene *
eqml_ui_frame(struct eqml_ui *ui)
{
	if (ui == NULL) {
		errno = EINVAL;
		return NULL;
	}
	return settle(ui) == -1 ? NULL : &ui->frame;
}

int
eqml_ui_present(struct eqml_ui *ui, eqml_present_fn present, void *cookie)
{
	const struct eqml_scene *frame;

	if (ui == NULL || present == NULL)
		return invalid();
	frame = eqml_ui_frame(ui);
	if (frame == NULL)
		return -1;
	/* A failed region stays in the list with the ones after it. */
	while (ui->damage_count != 0) {
		const struct eqml_region region = ui->damage[ui->damage_count - 1];

		if (present(cookie, frame, &region) == -1)
			return -1;
		ui->damage_count--;
	}
	return 0;
}

int
eqml_string_copy(char dest[EQML_STRING_CAP], const char *src)
{
	return dest == NULL ? invalid() : copy_text(dest, src);
}

/* Read a place %1 to %99. Return its size in bytes, or 0. */
static size_t
arg_place(const char *s, int *number)
{
	if (s[0] != '%' || s[1] < '0' || s[1] > '9')
		return 0;
	*number = s[1] - '0';
	if (s[2] < '0' || s[2] > '9')
		return *number != 0 ? 2 : 0;
	*number = *number * 10 + s[2] - '0';
	return *number != 0 ? 3 : 0;
}

int
eqml_string_arg(char dest[EQML_STRING_CAP], const char *format,
    const char *value)
{
	const size_t length = strlen(value);
	size_t used = 0;
	int least = 100, number;

	for (const char *s = format; *s != '\0'; s++)
		if (arg_place(s, &number) != 0 && number < least)
			least = number;
	while (*format != '\0') {
		size_t skip = arg_place(format, &number);
		const int here = skip != 0 && number == least;
		const size_t add = here ? length : 1;

		if (used + add >= EQML_STRING_CAP) {
			errno = E2BIG;
			return -1;
		}
		memcpy(dest + used, here ? value : format, add);
		used += add;
		format += here ? skip : 1;
	}
	dest[used] = '\0';
	return 0;
}

static int
anchored(const struct eqml_node *n, enum eqml_axis axis)
{
	return axis == EQML_AXIS_X ? (n->anchors & EQML_HCENTER) != 0 :
	    (n->anchors & EQML_VCENTER) != 0 || n->bottom_edge != EQML_EDGE_NONE;
}

static int
valid_easing(enum eqml_easing easing)
{
	return easing >= EQML_LINEAR && easing <= EQML_OUT_BOUNCE;
}

/* Each track moves one property that no other track or anchor controls. */
static int
valid_tracks(const struct eqml_ui *ui)
{
	const struct eqml_program *pg = ui->program;
	size_t i, j;

	if (pg->track_count > (size_t)NODE_LIMIT * 3 ||
	    (pg->track_count != 0 && pg->tracks == NULL))
		return 0;
	for (i = 0; i < pg->track_count; i++) {
		const struct eqml_track *t = &pg->tracks[i];
		const int opacity = t->axis == EQML_AXIS_OPACITY;
		uint64_t period = 0;

		if (t->node >= pg->node_count || t->keys == NULL ||
		    t->axis < EQML_AXIS_X || t->axis > EQML_AXIS_OPACITY ||
		    (opacity ? pg->nodes[t->node].opacity_area != -1 :
		    anchored(&pg->nodes[t->node], t->axis)) ||
		    (opacity && t->has_from && (t->from < 0 || t->from > 255)))
			return 0;
		for (j = 0; j < i; j++) {
			if (pg->tracks[j].node == t->node &&
			    pg->tracks[j].axis == t->axis)
				return 0;
		}
		for (j = 0; j < t->key_count; j++) {
			const struct eqml_key *k = &t->keys[j];

			if (!valid_easing(k->easing) || (opacity && !k->pause &&
			    (k->to < 0 || k->to > 255)))
				return 0;
			period += k->duration;
		}
		if (period == 0)
			return 0;
	}
	return 1;
}

/* The compiler gives first a node and then all that is in it, so that a frame
 * can leave out hidden nodes together. Another order works, too, but slower. */
static void
number_below(struct eqml_ui *ui)
{
	const struct eqml_node *nodes = ui->program->nodes;
	size_t i;

	for (i = 1; i < ui->program->node_count; i++) {
		int before = (int)i - 1;

		while (before > nodes[i].parent)
			before = nodes[before].parent;
		if (before != nodes[i].parent)
			return;
	}
	for (i = ui->program->node_count; i-- > 1;) {
		struct placement *p = &ui->places[nodes[i].parent];
		const size_t below = i - (size_t)nodes[i].parent +
		    ui->places[i].below;

		if (below > p->below)
			p->below = (uint16_t)below;
	}
}

struct eqml_ui *
eqml_ui_create(const struct eqml_scene *scene,
    void (*logger)(void *, const char *), void *cookie)
{
	struct eqml_ui *ui;
	const struct eqml_program *pg;
	/* One more, because calloc() can return NULL for none. */
	size_t i, length, visual = 1;

	if (scene == NULL || (pg = scene->program) == NULL || pg->nodes == NULL ||
	    !pg->node_count || pg->node_count > NODE_LIMIT ||
	    pg->string_count > STRING_LIMIT ||
	    pg->int_count > STRING_LIMIT ||
	    (pg->int_count != 0 && pg->ints == NULL) ||
	    !scene->width || !scene->height) {
		errno = EINVAL;
		return NULL;
	}
	ui = calloc(1, sizeof(*ui));
	if (ui == NULL)
		return NULL;
	ui->program = pg;
	ui->frame.width = scene->width;
	ui->frame.height = scene->height;
	ui->frame.background = scene->background;
	full_damage(ui);
	ui->grab = ui->hover = ui->last_click = -1;
	ui->flick = ui->glide = -1;
	ui->drag_distance = DRAG_DISTANCE;
	ui->uses = EQML_USES_ALL;
	ui->logger = logger;
	ui->cookie = cookie;
	ui->places = calloc(pg->node_count, sizeof(*ui->places));
	for (i = 0; i < pg->node_count; i++)
		visual += pg->nodes[i].kind == EQML_NODE_RECT ||
		    pg->nodes[i].kind == EQML_NODE_TEXT ||
		    pg->nodes[i].kind == EQML_NODE_IMAGE;
	ui->items = calloc(visual, sizeof(*ui->items));
	if (pg->string_count)
		ui->strings = calloc(pg->string_count, sizeof(*ui->strings));
	if (pg->int_count) {
		ui->ints = malloc(pg->int_count * sizeof(*ui->ints));
		if (ui->ints == NULL)
			goto fail;
		memcpy(ui->ints, pg->ints, pg->int_count * sizeof(*ui->ints));
	}
	if (ui->places == NULL || ui->items == NULL ||
	    (pg->string_count && ui->strings == NULL))
		goto fail;
	ui->frame.items = ui->items;
	for (i = 0; pg->texts != NULL && i < pg->string_count; i++)
		if (pg->texts[i] != NULL &&
		    fill_slot(&ui->strings[i], pg->texts[i]) == -1)
			goto fail;
	for (i = 0; i < pg->node_count; i++) {
		const struct eqml_node *n = &pg->nodes[i];
		if ((i == 0 ? n->parent != -1 : n->parent < 0 || (size_t)n->parent >= i) ||
		    n->kind > EQML_NODE_GRID ||
		    (n->kind == EQML_NODE_GRID && (n->columns == 0 ||
		    n->columns > EQML_GRID_COLUMNS)) ||
		    (n->kind == EQML_NODE_FLICKABLE && n->content != -1 &&
		    !valid_index(ui, n->content)) ||
		    (n->kind == EQML_NODE_IMAGE && (!eqml_bitmap_valid(n->bitmap) ||
		    n->width != n->bitmap->width || n->height != n->bitmap->height)) ||
		    (n->anchors & ~(EQML_HCENTER | EQML_VCENTER)) ||
		    n->bottom_edge > EQML_EDGE_BOTTOM ||
		    (n->bottom_edge && !valid_index(ui, n->bottom_target)) ||
		    (n->kind == EQML_NODE_TEXT && (n->pixel_size < 7 || n->pixel_size > 64 ||
		    n->text_slot < -1 || (n->text_slot >= 0 && (size_t)n->text_slot >= pg->string_count))) ||
		    (n->opacity_area != -1 && (!valid_index(ui, n->opacity_area) ||
		    pg->nodes[n->opacity_area].kind != EQML_NODE_AREA)) ||
		    (n->kind == EQML_NODE_AREA && n->drag_target != -1 &&
		    (!valid_index(ui, n->drag_target) || (n->drag_axes & ~3U) ||
		    n->min_x > n->max_x || n->min_y > n->max_y))) {
			errno = EINVAL;
			goto fail;
		}
		ui->places[i].bitmap = n->bitmap;
		ui->places[i].hidden = n->hidden;
		ui->places[i].local_transparency = n->transparency;
		ui->places[i].local_x = n->x;
		ui->places[i].local_y = n->y;
		ui->places[i].own_width = n->width;
		ui->places[i].own_height = n->height;
		ui->places[i].color = n->color;
		ui->places[i].shown.transparency = 255;
		if (n->kind == EQML_NODE_TEXT && n->text != NULL &&
		    (n->text_slot < 0 ? check_text(initial_text(n), TEXT_LIMIT,
		    &length) : fill_slot(&ui->strings[n->text_slot],
		    initial_text(n))) == -1)
			goto fail;
	}
	number_below(ui);
	if (!valid_tracks(ui)) {
		errno = EINVAL;
		goto fail;
	}
	resize_nodes(ui);
	if (eqml_ui_frame(ui) == NULL)
		goto fail;
	full_damage(ui);
	ui->created = 1;
	return ui;
fail:
	{
		int error = errno;
		eqml_ui_destroy(ui);
		errno = error;
	}
	return NULL;
}

static void
remove_animation(struct animation **link)
{
	struct animation *a = *link;

	*link = a->next;
	free(a);
}

void
eqml_ui_destroy(struct eqml_ui *ui)
{
	if (ui == NULL)
		return;
	while (ui->animations != NULL)
		remove_animation(&ui->animations);
	free(ui->places);
	free(ui->items);
	for (size_t i = 0; ui->strings != NULL &&
	    i < ui->program->string_count; i++) {
		if (ui->strings[i].text != NULL)
			wipe(ui->strings[i].text, ui->strings[i].room);
		free(ui->strings[i].text);
	}
	free(ui->strings);
	free(ui->ints);
	free(ui);
}

static int
valid_coordinate(const struct eqml_ui *ui, size_t node, enum eqml_axis axis)
{
	return ui != NULL && node < ui->program->node_count &&
	    (axis == EQML_AXIS_X || axis == EQML_AXIS_Y);
}

int32_t
eqml_ui_coordinate(struct eqml_ui *ui, size_t node, enum eqml_axis axis)
{
	const struct eqml_node *n;
	const struct placement *p, *parent;

	if (!valid_coordinate(ui, node, axis)) {
		errno = EINVAL;
		return 0;
	}
	n = &ui->program->nodes[node];
	p = &ui->places[node];
	/* A binding or a layout can move it. */
	if ((!ui->updating || ui->layout_stale || anchored(n, axis)) &&
	    settle(ui) == -1)
		return 0;
	if (!anchored(n, axis))
		return axis == EQML_AXIS_X ? p->local_x : p->local_y;
	if (place(ui, node) == -1)
		return 0;
	parent = n->parent >= 0 ? &ui->places[n->parent] : NULL;
	if (axis == EQML_AXIS_X)
		return narrow((int64_t)p->x - (parent != NULL ? parent->x : 0));
	return narrow((int64_t)p->y - (parent != NULL ? (int64_t)parent->y -
	    parent->scroll : 0));
}

static struct animation **
animation_for(struct eqml_ui *ui, const int32_t *coordinate)
{
	struct animation **link = &ui->animations;

	while (*link != NULL && (*link)->coordinate != coordinate)
		link = &(*link)->next;
	return link;
}

static void
stop_animation(struct eqml_ui *ui, const int32_t *coordinate)
{
	struct animation **link = animation_for(ui, coordinate);

	if (*link != NULL)
		remove_animation(link);
}

int
eqml_ui_set_coordinate(struct eqml_ui *ui, size_t node, enum eqml_axis axis,
    int32_t target, uint32_t duration)
{
	return eqml_ui_animate(ui, node, axis, target, duration, EQML_LINEAR);
}

int
eqml_ui_animate(struct eqml_ui *ui, size_t node, enum eqml_axis axis,
    int32_t target, uint32_t duration, enum eqml_easing easing)
{
	struct animation **link, *a;
	int32_t *coordinate;
	size_t i;

	if (!valid_coordinate(ui, node, axis) || !valid_easing(easing) ||
	    anchored(&ui->program->nodes[node], axis))
		return invalid();
	for (i = 0; i < ui->program->track_count; i++) {
		if (ui->program->tracks[i].node == node &&
		    ui->program->tracks[i].axis == axis)
			return invalid();
	}
	/* The first value of a binding has no way to it. */
	if (!ui->created)
		duration = 0;
	coordinate = axis == EQML_AXIS_X ? &ui->places[node].local_x : &ui->places[node].local_y;
	link = animation_for(ui, coordinate);
	a = *link;
	if (a != NULL && duration != 0 && a->to == target)
		return 0;
	if (duration == 0 || target == *coordinate) {
		if (a != NULL)
			remove_animation(link);
		if (target == *coordinate)
			return 0;
		*coordinate = target;
		ui->uses |= EQML_USES_PLACE;
		ui->recheck_pointer = ui->pointer_present;
		move_nodes(ui);
		return 0;
	}
	if (a == NULL) {
		a = malloc(sizeof(*a));
		if (a == NULL)
			return -1;
		*link = a;
		a->next = NULL;
		a->coordinate = coordinate;
	}
	a->from = *coordinate;
	a->to = target;
	a->start = ui->now;
	a->duration = duration;
	a->easing = easing;
	return 0;
}

int
eqml_ui_visible(struct eqml_ui *ui, size_t node)
{
	if (ui == NULL || node >= ui->program->node_count) {
		errno = EINVAL;
		return 0;
	}
	if (settle(ui) == -1)
		return 0;
	return ui->places[node].visible;
}

int
eqml_ui_set_bitmap(struct eqml_ui *ui, size_t node, const struct eqml_bitmap *bitmap)
{
	const struct eqml_node *n;
	struct placement *p;

	if (ui == NULL || node >= ui->program->node_count)
		return invalid();
	n = &ui->program->nodes[node];
	if (n->kind != EQML_NODE_IMAGE)
		return invalid();
	if (bitmap == NULL)
		bitmap = n->bitmap;
	if (!eqml_bitmap_valid(bitmap) || bitmap->width != n->width ||
	    bitmap->height != n->height)
		return invalid();
	p = &ui->places[node];
	p->bitmap = bitmap;
	p->changed = 1;
	move_nodes(ui);
	return 0;
}

int
eqml_ui_set_visible(struct eqml_ui *ui, size_t node, int visible)
{
	if (ui == NULL || node >= ui->program->node_count)
		return invalid();
	if (ui->places[node].hidden == !visible)
		return 0;
	ui->places[node].hidden = !visible;
	resize_nodes(ui);
	ui->recheck_pointer = ui->pointer_present || ui->hover >= 0;
	return 0;
}

int
eqml_ui_set_size(struct eqml_ui *ui, size_t node, uint16_t width,
    uint16_t height)
{
	struct placement *p;

	if (ui == NULL || node >= ui->program->node_count ||
	    (ui->program->nodes[node].kind == EQML_NODE_TEXT && height != 0) ||
	    is_positioner(ui->program->nodes[node].kind) ||
	    ui->program->nodes[node].kind == EQML_NODE_IMAGE)
		return invalid();
	p = &ui->places[node];
	if (p->own_width == width && p->own_height == height)
		return 0;
	p->own_width = width;
	p->own_height = height;
	/* The lines of a text can break at other places. */
	p->text_height = 0;
	p->changed = 1;
	resize_nodes(ui);
	ui->recheck_pointer = ui->pointer_present;
	return 0;
}

static int32_t
present_size(struct eqml_ui *ui, size_t node, int high)
{
	if (ui == NULL || node >= ui->program->node_count) {
		errno = EINVAL;
		return 0;
	}
	if (settle(ui) == -1)
		return 0;
	return high ? ui->places[node].height : ui->places[node].width;
}

int32_t
eqml_ui_width(struct eqml_ui *ui, size_t node)
{
	return present_size(ui, node, 0);
}

int32_t
eqml_ui_height(struct eqml_ui *ui, size_t node)
{
	return present_size(ui, node, 1);
}

int
eqml_ui_set_color(struct eqml_ui *ui, size_t node, uint16_t color)
{
	if (ui == NULL || node >= ui->program->node_count ||
	    (ui->program->nodes[node].kind != EQML_NODE_RECT &&
	    ui->program->nodes[node].kind != EQML_NODE_TEXT))
		return invalid();
	if (ui->places[node].color != color) {
		ui->places[node].color = color;
		move_nodes(ui);
	}
	return 0;
}

int
eqml_ui_set_label(struct eqml_ui *ui, size_t node, const char *text)
{
	struct placement *p;
	size_t length;

	if (ui == NULL || node >= ui->program->node_count || text == NULL ||
	    ui->program->nodes[node].kind != EQML_NODE_TEXT)
		return invalid();
	p = &ui->places[node];
	if (p->label == text)
		return 0;
	if (check_text(text, TEXT_LIMIT, &length) == -1)
		return -1;
	p->label = text;
	p->text_height = 0;
	p->changed = 1;
	resize_nodes(ui);
	return 0;
}

int32_t
eqml_ui_int(const struct eqml_ui *ui, size_t index)
{
	if (ui == NULL || index >= ui->program->int_count) {
		errno = EINVAL;
		return 0;
	}
	return ui->ints[index];
}

int
eqml_ui_set_int(struct eqml_ui *ui, size_t index, int32_t value)
{
	if (ui == NULL || index >= ui->program->int_count)
		return invalid();
	if (ui->ints[index] != value) {
		ui->ints[index] = value;
		ui->uses |= EQML_USES_VALUE(index);
	}
	return 0;
}

static int
is_flickable(const struct eqml_ui *ui, size_t node)
{
	return ui != NULL && node < ui->program->node_count &&
	    ui->program->nodes[node].kind == EQML_NODE_FLICKABLE;
}

/* Return whether the content moved. */
static int
scroll_to(struct eqml_ui *ui, size_t node, int64_t y)
{
	const int32_t last = last_scroll(ui, node);
	struct placement *p = &ui->places[node];

	if (y > last)
		y = last;
	if (y < 0)
		y = 0;
	if (p->scroll == y)
		return 0;
	p->scroll = (int32_t)y;
	ui->uses |= EQML_USES_SCROLL;
	move_nodes(ui);
	return 1;
}

int32_t
eqml_ui_content_y(struct eqml_ui *ui, size_t node)
{
	if (!is_flickable(ui, node)) {
		errno = EINVAL;
		return 0;
	}
	return settle(ui) == -1 ? 0 : ui->places[node].scroll;
}

int
eqml_ui_set_content_y(struct eqml_ui *ui, size_t node, int32_t y)
{
	if (!is_flickable(ui, node))
		return invalid();
	if (ui->glide == (int)node || ui->flick == (int)node)
		stop_flick(ui);
	/* The height of the content can change together with its place. */
	if (!ui->updating && settle(ui) == -1)
		return -1;
	(void)scroll_to(ui, node, y);
	return 0;
}

static int32_t
bar(struct eqml_ui *ui, size_t node, int32_t length, int size)
{
	int32_t all, part;

	if (!is_flickable(ui, node)) {
		errno = EINVAL;
		return 0;
	}
	if (!ui->updating && settle(ui) == -1)
		return 0;
	all = content_height(ui, node);
	part = size ? ui->places[node].height : ui->places[node].scroll;
	if (all <= ui->places[node].height)
		return size ? length : 0;
	return narrow(((int64_t)length * part + all / 2) / all);
}

int32_t
eqml_ui_bar_y(struct eqml_ui *ui, size_t node, int32_t length)
{
	return bar(ui, node, length, 0);
}

int32_t
eqml_ui_bar_height(struct eqml_ui *ui, size_t node, int32_t length)
{
	return bar(ui, node, length, 1);
}

void
eqml_ui_set_drag_distance(struct eqml_ui *ui, uint16_t distance)
{
	if (ui != NULL)
		ui->drag_distance = distance;
}

int
eqml_ui_pressed(struct eqml_ui *ui, size_t node)
{
	return ui != NULL && (ui->updating || settle(ui) == 0) && ui->grab >= 0 && (size_t)ui->grab == node;
}

int
eqml_ui_contains_press(struct eqml_ui *ui, size_t node)
{
	return eqml_ui_pressed(ui, node) && ui->inside;
}

const char *
eqml_ui_string(const struct eqml_ui *ui, size_t slot)
{
	if (ui == NULL || slot >= ui->program->string_count) {
		errno = EINVAL;
		return NULL;
	}
	return slot_text(ui, slot);
}

static int
set_string(struct eqml_ui *ui, size_t slot, const char *value)
{
	size_t i;

	if (strcmp(slot_text(ui, slot), value) == 0)
		return 0;
	if (ui->notifying >= 16) {
		errno = ELOOP;
		return -1;
	}
	if (fill_slot(&ui->strings[slot], value) == -1)
		return -1;
	/* A binding can use the text, too. */
	ui->uses |= EQML_USES_VALUE(slot);
	for (i = 0; i < ui->program->node_count; ++i) {
		if (ui->program->nodes[i].kind != EQML_NODE_TEXT ||
		    ui->program->nodes[i].text_slot != (int)slot)
			continue;
		ui->places[i].text_height = 0;
		ui->places[i].changed = 1;
	}
	resize_nodes(ui);
	/* Handler code may mutate arbitrary state beyond the current text. */
	if (ui->notifying != 0)
		full_damage(ui);
	if (ui->program->handler == NULL)
		return 0;
	for (i = 0; i < ui->program->node_count; ++i) {
		const struct eqml_node *n = &ui->program->nodes[i];
		if (n->kind == EQML_NODE_TEXT && n->text_slot == (int)slot) {
			int status;
			ui->notifying++;
			status = ui->program->handler(ui, i, EQML_TEXT_CHANGED, NULL);
			ui->notifying--;
			if (status == -1) {
				full_damage(ui);
				return -1;
			}
		}
	}
	return 0;
}

int
eqml_ui_set(struct eqml_ui *ui, size_t slot, const char *value)
{
	size_t i, length;

	if (ui == NULL || slot >= ui->program->string_count || value == NULL)
		return invalid();
	if (check_text(value, TEXT_LIMIT, &length) == -1)
		return -1;
	/* An assignment ends the binding of the text to its qsTr(). What update()
	 * sets has another binding, but not what a handler sets during it. */
	for (i = 0; (!ui->updating || ui->notifying != 0) && i < ui->program->node_count; ++i)
		if (ui->program->nodes[i].kind == EQML_NODE_TEXT &&
		    ui->program->nodes[i].text_slot == (int)slot)
			ui->places[i].text_set = 1;
	return set_string(ui, slot, value);
}

int
eqml_ui_retranslate(struct eqml_ui *ui)
{
	size_t i;

	if (ui == NULL)
		return invalid();
	for (i = 0; i < ui->program->node_count; i++)
		ui->places[i].text_height = 0;
	for (i = 0; i < ui->program->node_count; i++) {
		const struct eqml_node *n = &ui->program->nodes[i];

		if (n->kind != EQML_NODE_TEXT || n->context == NULL ||
		    n->text_slot < 0 || ui->places[i].text_set)
			continue;
		if (set_string(ui, (size_t)n->text_slot, initial_text(n)) == -1)
			return -1;
	}
	ui->uses |= EQML_USES_LANGUAGE;
	resize_nodes(ui);
	full_damage(ui);
	return settle(ui);
}

int
eqml_ui_set_language(struct eqml_ui *ui, const char *name)
{
	if (ui == NULL || name == NULL)
		return invalid();
	if (strcmp(name, eqml_language()) == 0)
		return 0;
	eqml_select_language(name);
	return eqml_ui_retranslate(ui);
}

void
eqml_ui_log(struct eqml_ui *ui, const char *value)
{
	if (ui != NULL && ui->logger != NULL && value != NULL)
		ui->logger(ui->cookie, value);
}

void
eqml_ui_set_signal_handler(struct eqml_ui *ui,
    void (*handler)(void *, const char *), void *cookie)
{
	if (ui != NULL) {
		ui->signal_handler = handler;
		ui->signal_cookie = cookie;
	}
}

void
eqml_ui_emit(struct eqml_ui *ui, const char *name)
{
	if (ui != NULL && ui->signal_handler != NULL && name != NULL)
		ui->signal_handler(ui->signal_cookie, name);
}

void
eqml_ui_emit_values(struct eqml_ui *ui, const char *name,
    const int32_t *values, size_t count)
{
	const int32_t *outer;
	size_t outer_count;

	if (ui == NULL)
		return;
	outer = ui->arguments;
	outer_count = ui->argument_count;
	ui->arguments = values;
	ui->argument_count = count;
	eqml_ui_emit(ui, name);
	ui->arguments = outer;
	ui->argument_count = outer_count;
}

int32_t
eqml_ui_argument(const struct eqml_ui *ui, size_t index)
{
	return ui != NULL && index < ui->argument_count ?
	    ui->arguments[index] : 0;
}

struct eqml_point
eqml_ui_map(struct eqml_ui *ui, size_t from, size_t to, int32_t x, int32_t y)
{
	struct eqml_point p = { 0, 0 };
	if (ui == NULL || from >= ui->program->node_count || to >= ui->program->node_count) {
		errno = EINVAL;
		return p;
	}
	if (settle(ui) == -1 || place(ui, from) == -1 || place(ui, to) == -1)
		return p;
	p.x = narrow((int64_t)x + ui->places[from].x - ui->places[to].x);
	p.y = narrow((int64_t)y + ui->places[from].y - ui->places[to].y);
	return p;
}

static int
in_region(const struct eqml_region *r, struct eqml_point at)
{
	return at.x >= r->x && at.y >= r->y && at.x < r->x + r->width &&
	    at.y < r->y + r->height;
}

static int
contains(const struct placement *p, struct eqml_point at)
{
	return at.x >= p->x && at.y >= p->y &&
	    (int64_t)at.x - p->x < p->width && (int64_t)at.y - p->y < p->height;
}

static int
hit(const struct eqml_ui *ui, uint32_t button)
{
	size_t i = ui->program->node_count;
	while (i != 0) {
		const struct eqml_node *n = &ui->program->nodes[--i];
		if (n->kind == EQML_NODE_AREA && ui->places[i].visible &&
		    (button ? (n->buttons & button) != 0 : n->hover) &&
		    contains(&ui->places[i], ui->pointer) &&
		    in_region(&ui->places[i].clip, ui->pointer))
			return (int)i;
	}
	return -1;
}

/* Find the flickable for a finger on this area, or on none with -1. */
static int
find_flickable(const struct eqml_ui *ui, int area)
{
	const struct eqml_node *nodes = ui->program->nodes;
	size_t i = ui->program->node_count;

	for (; area >= 0; area = nodes[area].parent) {
		if (nodes[area].kind == EQML_NODE_FLICKABLE)
			return area;
		if (nodes[area].parent < 0)
			return -1;
	}
	while (i-- > 0)
		if (nodes[i].kind == EQML_NODE_FLICKABLE &&
		    ui->places[i].visible &&
		    contains(&ui->places[i], ui->pointer) &&
		    in_region(&ui->places[i].clip, ui->pointer))
			return (int)i;
	return -1;
}

static int
emit(struct eqml_ui *ui, int node, enum eqml_signal sig, int click)
{
	struct eqml_mouse m;
	const struct placement *p;

	if (settle(ui) == -1)
		return -1;
	if (node < 0 || ui->program->handler == NULL ||
	    (!ui->places[node].visible && sig != EQML_EXITED && sig != EQML_CLICKED))
		return 0;
	p = &ui->places[node];
	m.x = narrow((int64_t)ui->pointer.x - p->x);
	m.y = narrow((int64_t)ui->pointer.y - p->y);
	m.button = ui->button;
	m.modifiers = ui->modifiers;
	m.was_held = ui->held;
	m.is_click = click;
	return ui->program->handler(ui, (size_t)node, sig, &m);
}

/* An opacity and the bindings can use the area under the finger. */
static void
changed_press(struct eqml_ui *ui)
{
	ui->uses |= EQML_USES_PRESS;
	ui->stale = 1;
}

static int
hover(struct eqml_ui *ui, int node)
{
	int previous = ui->hover;

	if (previous == node)
		return 0;
	ui->hover = node;
	if (emit(ui, previous, EQML_EXITED, 0) == -1 ||
	    emit(ui, node, EQML_ENTERED, 0) == -1)
		return -1;
	return 1;
}

static int
far_apart(const struct eqml_ui *ui, struct eqml_point a, struct eqml_point b)
{
	return llabs((int64_t)a.x - b.x) > ui->drag_distance ||
	    llabs((int64_t)a.y - b.y) > ui->drag_distance;
}

static int
hold_timeout(const struct eqml_ui *ui, uint64_t now)
{
	uint64_t elapsed;
	unsigned int hold;

	if (ui->grab < 0 || ui->hold_done || ui->doubled ||
	    !(ui->program->nodes[ui->grab].signals & (1U << EQML_PRESS_AND_HOLD)))
		return -1;
	elapsed = now >= ui->down_time ? now - ui->down_time : 0;
	hold = ui->program->nodes[ui->grab].hold_ms;
	if (hold == 0)
		hold = HOLD_MS;
	return elapsed >= hold ? 0 : (int)(hold - elapsed);
}

/* Nobody sees the motion of a hidden node, and its value depends only on the
 * time. Thus it needs no ticks until it is visible again. */
static int
track_shows(const struct eqml_ui *ui, const struct eqml_track *t)
{
	int node = (int)t->node;

	if (ui->program->reads_places)
		return 1;
	while (node >= 0 && !ui->places[node].hidden)
		node = ui->program->nodes[node].parent;
	return node < 0;
}

/* The last tick has given their last values to the tracks that are over. */
static int
tracks_move(const struct eqml_ui *ui)
{
	for (size_t i = 0; i < ui->program->track_count; i++) {
		const struct eqml_track *t = &ui->program->tracks[i];
		uint64_t period = 0;

		for (size_t k = 0; k < t->key_count; k++)
			period += t->keys[k].duration;
		if ((t->loops == 0 || (ui->now - ui->track_start) / period <
		    t->loops) && track_shows(ui, t))
			return 1;
	}
	return 0;
}

int
eqml_ui_timeout(const struct eqml_ui *ui, uint64_t now)
{
	const struct animation *a;
	uint64_t sampled, next, elapsed;
	int timeout, delay;

	if (ui == NULL)
		return -1;
	if (ui->recheck_pointer || ui->uses != 0)
		return 0;
	if (now < ui->now)
		now = ui->now;
	timeout = hold_timeout(ui, now);
	if (ui->glide >= 0) {
		sampled = ui->now - ui->glide_start;
		next = sampled - sampled % FRAME_MS + FRAME_MS;
		elapsed = now - ui->glide_start;
		delay = elapsed < next ? (int)(next - elapsed) : 0;
		if (timeout < 0 || delay < timeout)
			timeout = delay;
	}
	if (ui->program->track_count != 0 && !ui->tracks_done &&
	    !ui->tracks_started)
		return 0;
	if (!ui->tracks_done && tracks_move(ui)) {
		sampled = ui->now - ui->track_start;
		next = sampled - sampled % FRAME_MS + FRAME_MS;
		elapsed = now - ui->track_start;
		delay = elapsed < next ? (int)(next - elapsed) : 0;
		if (timeout < 0 || delay < timeout)
			timeout = delay;
	}
	for (a = ui->animations; a != NULL; a = a->next) {
		sampled = ui->now - a->start;
		next = sampled - sampled % FRAME_MS + FRAME_MS;
		if (next > a->duration)
			next = a->duration;
		elapsed = now - a->start;
		delay = elapsed < next ? (int)(next - elapsed) : 0;
		if (timeout < 0 || delay < timeout)
			timeout = delay;
	}
	return timeout;
}

/* Curves map 0..ONE to 0..ONE. The Back curves go outside of this range. */
#define ONE 65536

static int32_t
quarter_sine(int32_t t)
{
	static const uint32_t table[33] = {
		0, 3216, 6424, 9616, 12785, 15924, 19024, 22078, 25080, 28020,
		30893, 33692, 36410, 39040, 41576, 44011, 46341, 48559, 50660,
		52639, 54491, 56212, 57798, 59244, 60547, 61705, 62714, 63572,
		64277, 64827, 65220, 65457, 65536
	};
	const int32_t i = t >> 11, part = t & 2047;

	if (i >= 32)
		return ONE;
	return (int32_t)table[i] +
	    (((int32_t)table[i + 1] - (int32_t)table[i]) * part >> 11);
}

static int32_t
multiply(int32_t a, int32_t b)
{
	return (int32_t)(((int64_t)a * b + ONE / 2) / ONE);
}

static int32_t
out_bounce(int32_t t)
{
	/* 7.5625 t^2 in four arcs, with the constants of Easing.OutBounce. */
	static const struct { int32_t end, middle, base; } arcs[4] = {
		{ 23831, 0, 0 }, { 47663, 35747, 49152 },
		{ 59578, 53620, 61440 }, { ONE + 1, 62557, 64512 }
	};
	size_t i = 0;

	while (t >= arcs[i].end)
		i++;
	t -= arcs[i].middle;
	return (int32_t)((int64_t)t * t * 121 / 16 / ONE) + arcs[i].base;
}

static int32_t
ease(enum eqml_easing easing, int32_t t)
{
	const int32_t back = 111514; /* 1.70158, an overshoot of 10 % */
	const int32_t u = ONE - t;

	switch (easing) {
	case EQML_LINEAR:
		break;
	case EQML_IN_QUAD:
		return multiply(t, t);
	case EQML_OUT_QUAD:
		return ONE - multiply(u, u);
	case EQML_IN_OUT_QUAD:
		return t < ONE / 2 ? 2 * multiply(t, t) :
		    ONE - 2 * multiply(u, u);
	case EQML_IN_CUBIC:
		return multiply(multiply(t, t), t);
	case EQML_OUT_CUBIC:
		return ONE - multiply(multiply(u, u), u);
	case EQML_IN_OUT_CUBIC:
		return t < ONE / 2 ? 4 * multiply(multiply(t, t), t) :
		    ONE - 4 * multiply(multiply(u, u), u);
	case EQML_IN_SINE:
		return ONE - quarter_sine(u);
	case EQML_OUT_SINE:
		return quarter_sine(t);
	case EQML_IN_OUT_SINE:
		return t < ONE / 2 ? (ONE - quarter_sine(ONE - 2 * t)) / 2 :
		    (ONE + quarter_sine(2 * t - ONE)) / 2;
	case EQML_IN_BACK:
		return multiply(multiply(t, t), multiply(back + ONE, t) - back);
	case EQML_OUT_BACK:
		return ONE -
		    multiply(multiply(u, u), multiply(back + ONE, u) - back);
	case EQML_IN_BOUNCE:
		return ONE - out_bounce(u);
	case EQML_OUT_BOUNCE:
		return out_bounce(t);
	}
	return t;
}

/* The value after "elapsed" of "duration", for elapsed < duration. */
static int32_t
interpolate(int32_t from, int32_t to, uint32_t elapsed, uint32_t duration,
    enum eqml_easing easing)
{
	int64_t sum, half;

	if (easing == EQML_LINEAR) {
		/* The weighted sum and rounding fit int64_t for all int32
		 * coordinates and uint32 durations. */
		sum = ((int64_t)duration - elapsed) * from + (int64_t)elapsed * to;
		half = duration / 2U;
		return (int32_t)((sum + (sum < 0 ? -half : half)) / duration);
	}
	sum = ((int64_t)to - from) *
	    ease(easing, (int32_t)((uint64_t)elapsed * ONE / duration));
	half = ONE / 2;
	return narrow(from + (sum + (sum < 0 ? -half : half)) / ONE);
}

/* The value of a track at a time since its start. */
static int32_t
track_value(const struct eqml_ui *ui, const struct eqml_track *t,
    uint64_t elapsed, int *active)
{
	const struct eqml_node *n = &ui->program->nodes[t->node];
	int32_t value, last;
	uint64_t period = 0, pass;
	size_t i;

	if (t->has_from)
		value = t->from;
	else if (t->axis == EQML_AXIS_OPACITY)
		value = 255 - n->transparency;
	else
		value = t->axis == EQML_AXIS_X ? n->x : n->y;
	last = value;
	for (i = 0; i < t->key_count; i++) {
		period += t->keys[i].duration;
		if (!t->keys[i].pause)
			last = t->keys[i].to;
	}
	pass = elapsed / period;
	if (t->loops != 0 && pass >= t->loops)
		return last;
	*active = 1;
	if (pass != 0 && !t->has_from)
		value = last;
	elapsed -= pass * period;
	for (i = 0; elapsed >= t->keys[i].duration; i++) {
		elapsed -= t->keys[i].duration;
		if (!t->keys[i].pause)
			value = t->keys[i].to;
	}
	if (t->keys[i].pause)
		return value;
	return interpolate(value, t->keys[i].to, (uint32_t)elapsed,
	    t->keys[i].duration, t->keys[i].easing);
}

static int
advance_tracks(struct eqml_ui *ui)
{
	size_t i;
	int changed = 0, active = 0;

	if (ui->program->track_count == 0 || ui->tracks_done)
		return 0;
	if (!ui->tracks_started) {
		ui->tracks_started = 1;
		ui->track_start = ui->now;
	}
	for (i = 0; i < ui->program->track_count; i++) {
		const struct eqml_track *t = &ui->program->tracks[i];
		struct placement *p = &ui->places[t->node];
		int32_t value = track_value(ui, t, ui->now - ui->track_start,
		    &active);

		if (t->axis == EQML_AXIS_OPACITY) {
			/* The Back curves can leave the range of an opacity. */
			value = 255 - (value < 0 ? 0 : value > 255 ? 255 : value);
			if (value != p->local_transparency) {
				p->local_transparency = (uint8_t)value;
				changed |= track_shows(ui, t);
			}
		} else {
			int32_t *coordinate = t->axis == EQML_AXIS_X ?
			    &p->local_x : &p->local_y;

			if (value != *coordinate) {
				*coordinate = value;
				changed |= track_shows(ui, t);
			}
		}
	}
	ui->tracks_done = !active;
	return changed;
}

/* The content goes on after the finger and slows down, as in a Flickable. */
static int
advance_glide(struct eqml_ui *ui)
{
	const int speed = abs(ui->speed);
	const int end = speed * 1000 / FLICK_SLOWS;
	int64_t t, way;
	int node = ui->glide, moved;

	if (node < 0)
		return 0;
	t = ui->now - ui->glide_start < (uint64_t)end ?
	    (int64_t)(ui->now - ui->glide_start) : end;
	way = t * speed / 1000 - FLICK_SLOWS * t * t / 2000000;
	moved = scroll_to(ui, (size_t)node, (int64_t)ui->glide_from +
	    (ui->speed < 0 ? -way : way));
	if (t == end || ui->places[node].scroll == (ui->speed < 0 ? 0 :
	    last_scroll(ui, (size_t)node)))
		ui->glide = -1;
	return moved;
}

static int
advance_animations(struct eqml_ui *ui)
{
	struct animation **link = &ui->animations, *a;
	int changed = advance_tracks(ui) | advance_glide(ui);

	while ((a = *link) != NULL) {
		uint64_t elapsed = ui->now - a->start;
		int32_t value;

		if (elapsed >= a->duration) {
			value = a->to;
		} else {
			value = interpolate(a->from, a->to, (uint32_t)elapsed,
			    a->duration, a->easing);
		}
		if (value != *a->coordinate) {
			*a->coordinate = value;
			changed = 1;
		}
		if (elapsed >= a->duration)
			remove_animation(link);
		else
			link = &a->next;
	}
	if (!changed)
		return 0;
	ui->uses |= EQML_USES_PLACE;
	move_nodes(ui);
	return settle(ui) == -1 ? -1 : 1;
}

/* Geometry can move beneath a stationary pointer between device events. */
static int
update_pointer(struct eqml_ui *ui)
{
	if (ui->grab >= 0) {
		int inside = contains(&ui->places[ui->grab], ui->pointer);

		if (inside != ui->inside) {
			ui->inside = inside;
			changed_press(ui);
			return hover(ui, inside ? ui->grab : -1);
		}
	} else if (ui->pointer_present)
		return hover(ui, hit(ui, 0));
	return 0;
}

int
eqml_ui_tick(struct eqml_ui *ui, uint64_t now)
{
	int changed, pending;

	if (ui == NULL)
		return invalid();
	if (now > ui->now)
		ui->now = now;
	pending = ui->uses != 0;
	if (settle(ui) == -1)
		return -1;
	changed = advance_animations(ui);
	if (changed == -1)
		return -1;
	changed |= pending;
	if (changed || ui->recheck_pointer) {
		int pointer;

		ui->recheck_pointer = 0;
		pointer = update_pointer(ui);
		if (pointer == -1)
			return -1;
		changed |= pointer;
	}
	if (hold_timeout(ui, ui->now) != 0)
		return changed;
	ui->hold_done = 1;
	if (!ui->inside || ui->dragging)
		return changed;
	ui->held = 1;
	return emit(ui, ui->grab, EQML_PRESS_AND_HOLD, 0) == -1 ? -1 : 1;
}

static int32_t
bounded_position(int32_t origin, int32_t now, int32_t start, int32_t low, int32_t high)
{
	int64_t position = (int64_t)origin + now - start;
	if (position < low)
		return low;
	if (position > high)
		return high;
	return (int32_t)position;
}

/* The area loses the finger. */
static int
cancel_press(struct eqml_ui *ui)
{
	const int area = ui->grab;

	if (area < 0)
		return 0;
	ui->grab = ui->last_click = -1;
	ui->button = 0;
	ui->inside = ui->held = 0;
	changed_press(ui);
	return emit(ui, area, EQML_CANCELED, 0) == -1 || hover(ui, -1) == -1 ?
	    -1 : 1;
}

static void
add_sample(struct eqml_ui *ui)
{
	const unsigned int at = ui->sample_count++ % SAMPLES;

	ui->samples[at].y = ui->pointer.y;
	ui->samples[at].at = ui->now;
}

/* Move the content with the finger. Return 1 after a change. */
static int
flick(struct eqml_ui *ui)
{
	const size_t node = (size_t)ui->flick;
	int changed;

	if (!ui->flicking) {
		if (llabs((int64_t)ui->pointer.y - ui->down.y) <=
		    ui->drag_distance || last_scroll(ui, node) == 0 ||
		    (ui->grab >= 0 && (ui->dragging ||
		    ui->program->nodes[ui->grab].keep_press)))
			return 0;
		if (cancel_press(ui) == -1)
			return -1;
		if (ui->flick < 0)
			return 1;
		/* Start here, so that the content does not jump. */
		ui->flicking = 1;
		ui->drag_start = ui->pointer;
		ui->drag_origin.y = ui->places[node].scroll;
		ui->sample_count = 0;
		add_sample(ui);
		return 1;
	}
	add_sample(ui);
	changed = scroll_to(ui, node, (int64_t)ui->drag_origin.y +
	    ui->drag_start.y - ui->pointer.y);
	return settle(ui) == -1 ? -1 : changed;
}

/* The finger leaves the content. */
static int
end_flick(struct eqml_ui *ui)
{
	const int node = ui->flick;
	unsigned int first, last;
	int64_t time, speed = 0;

	if (flick(ui) == -1)
		return -1;
	if (ui->flick < 0)
		return 1;
	stop_flick(ui);
	/* After a pause of the finger, the time of these samples is long. */
	last = (ui->sample_count + SAMPLES - 1) % SAMPLES;
	first = ui->sample_count < SAMPLES ? 0 : ui->sample_count % SAMPLES;
	time = (int64_t)(ui->samples[last].at - ui->samples[first].at);
	if (time > 0)
		speed = ((int64_t)ui->samples[first].y -
		    ui->samples[last].y) * 1000 / time;
	speed = speed > FLICK_LIMIT ? FLICK_LIMIT :
	    speed < -FLICK_LIMIT ? -FLICK_LIMIT : speed;
	if (llabs(speed) < FLICK_LEAST)
		return 1;
	ui->speed = (int32_t)speed;
	ui->glide = node;
	ui->glide_from = ui->places[node].scroll;
	ui->glide_start = ui->now;
	return 1;
}

static int
move(struct eqml_ui *ui)
{
	const struct eqml_node *area;
	int inside, changed = 0;

	if (ui->flick >= 0) {
		changed = flick(ui);
		if (changed != 0 || ui->flicking)
			return changed;
	}
	if (ui->grab < 0 && ui->flick >= 0)
		return 0;
	if (ui->grab < 0)
		return hover(ui, hit(ui, 0));
	area = &ui->program->nodes[ui->grab];
	if (area->drag_target >= 0) {
		struct placement *p = &ui->places[area->drag_target];
		int32_t x = p->local_x, y = p->local_y;
		if (area->drag_axes & 1)
			x = bounded_position(ui->drag_origin.x, ui->pointer.x, ui->drag_start.x,
			    area->min_x, area->max_x);
		if (area->drag_axes & 2)
			y = bounded_position(ui->drag_origin.y, ui->pointer.y, ui->drag_start.y,
			    area->min_y, area->max_y);
		changed = x != p->local_x || y != p->local_y;
		if (!ui->moved) {
			if (changed && far_apart(ui, ui->down, ui->pointer)) {
				/* Smoothed drag starts at the threshold crossing. */
				ui->drag_start = ui->pointer;
				ui->moved = 1;
			}
			changed = 0;
		} else {
			ui->dragging = 1;
		}
		if (changed) {
			if (area->drag_axes & 1)
				stop_animation(ui, &p->local_x);
			if (area->drag_axes & 2)
				stop_animation(ui, &p->local_y);
			p->local_x = x;
			p->local_y = y;
			ui->uses |= EQML_USES_PLACE;
			move_nodes(ui);
			if (settle(ui) == -1)
				return -1;
		}
	}
	/* A handler before this movement can have hidden the area. */
	if (ui->grab < 0)
		return 1;
	if (area->signals & (1U << EQML_POSITION_CHANGED)) {
		if (emit(ui, ui->grab, EQML_POSITION_CHANGED, 0) == -1)
			return -1;
		changed = 1;
		if (ui->grab < 0)
			return changed;
	}
	inside = contains(&ui->places[ui->grab], ui->pointer);
	if (inside != ui->inside) {
		ui->inside = inside;
		changed_press(ui);
		return hover(ui, inside ? ui->grab : -1);
	}
	return changed;
}

static int
press(struct eqml_ui *ui, uint32_t button, uint64_t now)
{
	const struct eqml_node *n;
	int target;

	if (ui->grab >= 0 || button == 0)
		return 0;
	target = hit(ui, button);
	ui->flick = find_flickable(ui, target);
	ui->flicking = 0;
	ui->down = ui->pointer;
	if (ui->glide >= 0 && ui->flick == ui->glide) {
		/* A touch stops the content, and does nothing else. */
		ui->glide = -1;
		ui->flicking = 1;
		ui->drag_start = ui->pointer;
		ui->drag_origin.y = ui->places[ui->flick].scroll;
		ui->sample_count = 0;
		add_sample(ui);
		return 1;
	}
	if (target < 0) {
		ui->last_click = -1;
		return hover(ui, -1);
	}
	n = &ui->program->nodes[target];
	ui->grab = target;
	ui->drag_start = ui->pointer;
	changed_press(ui);
	ui->button = button;
	ui->inside = 1;
	ui->moved = ui->held = ui->hold_done = ui->dragging = 0;
	ui->doubled = ui->last_click == target && button == ui->last_button &&
	    now >= ui->last_time && now - ui->last_time <= DOUBLE_MS &&
	    !far_apart(ui, ui->last_point, ui->pointer) &&
	    (n->signals & (1U << EQML_DOUBLE_CLICKED));
	ui->last_click = -1;
	ui->down_time = now;
	if (n->drag_target >= 0) {
		ui->drag_origin.x = ui->places[n->drag_target].local_x;
		ui->drag_origin.y = ui->places[n->drag_target].local_y;
	}
	if (hover(ui, target) == -1 ||
	    emit(ui, target, ui->doubled ? EQML_DOUBLE_CLICKED : EQML_PRESSED, 0) == -1)
		return -1;
	return 1;
}

static int
release(struct eqml_ui *ui, uint32_t button)
{
	int target = ui->grab, click;

	if (ui->flicking)
		return end_flick(ui);
	if (target < 0)
		ui->flick = -1;
	if (target < 0 || button != ui->button)
		return 0;
	if (move(ui) == -1)
		return -1;
	if (ui->flicking)
		return end_flick(ui);
	ui->flick = -1;
	if (ui->grab != target)
		return 1;
	click = ui->inside && !ui->dragging;
	ui->grab = -1;
	ui->inside = 0;
	changed_press(ui);
	/* Qt Quick emits released for the second lift, but not clicked. */
	if (emit(ui, target, EQML_RELEASED, click) == -1)
		return -1;
	/* The accepted release owns its click, even if onReleased hides the area. */
	if (click && !ui->held && !ui->doubled) {
		if (emit(ui, target, EQML_CLICKED, 1) == -1)
			return -1;
		if (settle(ui) == -1)
			return -1;
		ui->last_click = ui->places[target].visible ? target : -1;
		ui->last_button = button;
		ui->last_point = ui->down;
		ui->last_time = ui->down_time;
	}
	ui->button = 0;
	/* After a primary-contact lift the touchscreen has no hover point. */
	return hover(ui, -1) == -1 ? -1 : 1;
}

int
eqml_ui_pointer(struct eqml_ui *ui, enum eqml_phase phase, int32_t x,
    int32_t y, uint32_t button, uint32_t modifiers, uint64_t now)
{
	int timer, changed;

	if (ui == NULL || phase < EQML_DOWN || phase > EQML_CANCEL)
		return invalid();
	if (phase == EQML_CANCEL) {
		changed = ui->grab >= 0 || ui->hover >= 0 || ui->flicking;
		if (cancel_press(ui) == -1)
			return -1;
		stop_flick(ui);
		ui->last_click = -1;
		ui->pointer_present = ui->recheck_pointer = 0;
		ui->inside = ui->held = 0;
		ui->button = 0;
		timer = eqml_ui_tick(ui, now);
		if (timer == -1 || hover(ui, -1) == -1)
			return -1;
		return changed || timer;
	}
	timer = eqml_ui_tick(ui, now);
	if (timer == -1)
		return -1;
	ui->pointer = (struct eqml_point){ x, y };
	ui->modifiers = modifiers;
	ui->pointer_present = phase != EQML_UP || (ui->grab >= 0 && button != ui->button);
	switch (phase) {
	case EQML_DOWN:
		changed = press(ui, button, ui->now);
		break;
	case EQML_UP:
		changed = release(ui, button);
		if (changed == 0 && !ui->pointer_present)
			changed = hover(ui, -1);
		break;
	default:
		changed = move(ui);
		break;
	}
	return changed == 0 ? timer : changed;
}
