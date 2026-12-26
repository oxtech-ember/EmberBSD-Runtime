/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

/* Columns, rows, flickables, clips, round corners and bindings. */

#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "eqml_input.h"

#define SIDE 100
#define PLAIN .opacity_area = -1, .drag_target = -1, .text_slot = -1, \
	.content = -1

enum { ROOT, LIST, COLUMN, FIRST, FIRST_AREA, SECOND, THIRD, TITLE, KNOB,
	KNOB_AREA, BAR, ROW, LEFT, RIGHT, NODES };

static uint16_t screen[2][SIDE][SIDE];
static unsigned int events[16];
static int updates;

static int
handle(struct eqml_ui *ui, size_t node, enum eqml_signal signal,
    const struct eqml_mouse *mouse)
{
	(void)node;
	events[signal]++;
	if (signal == EQML_CLICKED) {
		const int32_t values[] = { 7, mouse->x };

		eqml_ui_emit_values(ui, "chosen", values, 2);
		return eqml_ui_set_int(ui, 0, eqml_ui_int(ui, 0) + 1);
	}
	return 0;
}

/* As the compiler writes them: the height of a rectangle, a color, and a bar. */
static int
update(struct eqml_ui *ui, unsigned int uses)
{
	updates++;
	if ((uses & EQML_USES_VALUE(0)) && eqml_ui_set_size(ui, SECOND, 80,
	    (uint16_t)(20 + 10 * eqml_ui_int(ui, 0))) == -1)
		return -1;
	if ((uses & EQML_USES_VALUE(1)) &&
	    eqml_ui_set_visible(ui, THIRD, eqml_ui_int(ui, 1)) == -1)
		return -1;
	if ((uses & EQML_USES_PRESS) && eqml_ui_set_color(ui, FIRST,
	    eqml_ui_contains_press(ui, FIRST_AREA) ? 0xffff : 0x1111) == -1)
		return -1;
	if ((uses & EQML_USES_SCROLL) && (eqml_ui_set_coordinate(ui, BAR,
	    EQML_AXIS_Y, eqml_ui_bar_y(ui, LIST, 60), 0) == -1 ||
	    eqml_ui_set_size(ui, BAR, 4, (uint16_t)eqml_ui_bar_height(ui, LIST,
	    60)) == -1))
		return -1;
	return 0;
}

static const struct eqml_node nodes[NODES] = {
	[ROOT] = { .kind = EQML_NODE_RECT, .parent = -1, .width = SIDE,
	    .height = SIDE, .color = 1, PLAIN },
	[LIST] = { .kind = EQML_NODE_FLICKABLE, .parent = ROOT, .x = 5, .y = 10,
	    .width = 90, .height = 60, .clip = 1, .opacity_area = -1,
	    .drag_target = -1, .text_slot = -1, .content = COLUMN },
	[COLUMN] = { .kind = EQML_NODE_COLUMN, .parent = LIST, .spacing = 5,
	    PLAIN },
	[FIRST] = { .kind = EQML_NODE_RECT, .parent = COLUMN, .width = 80,
	    .height = 40, .color = 0x1111, .radius = 9, PLAIN },
	[FIRST_AREA] = { .kind = EQML_NODE_AREA, .parent = FIRST, .width = 80,
	    .height = 40, .buttons = 1, .signals = 1U << EQML_CLICKED, PLAIN },
	[SECOND] = { .kind = EQML_NODE_RECT, .parent = COLUMN, .width = 80,
	    .height = 20, .color = 0x2222, .radius = 200, PLAIN },
	[THIRD] = { .kind = EQML_NODE_RECT, .parent = COLUMN, .width = 60,
	    .height = 30, .color = 0x3333, .transparency = 100, PLAIN },
	[TITLE] = { .kind = EQML_NODE_TEXT, .parent = COLUMN, .pixel_size = 10,
	    .text = "one\ntwo", .color = 0xffff, PLAIN },
	[KNOB] = { .kind = EQML_NODE_RECT, .parent = COLUMN, .width = 30,
	    .height = 10, .color = 0x4444, PLAIN },
	[KNOB_AREA] = { .kind = EQML_NODE_AREA, .parent = KNOB, .width = 30,
	    .height = 10, .buttons = 1, .keep_press = 1, .hold_ms = 100,
	    .signals = 1U << EQML_POSITION_CHANGED | 1U << EQML_PRESS_AND_HOLD,
	    PLAIN },
	[BAR] = { .kind = EQML_NODE_RECT, .parent = ROOT, .x = 96, .width = 4,
	    .height = 1, .color = 0x5555, .radius = 2, PLAIN },
	[ROW] = { .kind = EQML_NODE_ROW, .parent = ROOT, .y = 80, .spacing = 3,
	    PLAIN },
	[LEFT] = { .kind = EQML_NODE_RECT, .parent = ROW, .width = 10,
	    .height = 8, .color = 0x6666, PLAIN },
	[RIGHT] = { .kind = EQML_NODE_RECT, .parent = ROW, .width = 10,
	    .height = 12, .color = 0x7777, PLAIN }
};
static const int32_t ints[] = { 0, 1 };
static const struct eqml_program program = { .nodes = nodes,
	.node_count = NODES, .handler = handle, .ints = ints, .int_count = 2,
	.update = update };
static const struct eqml_scene scene = { .width = SIDE, .height = SIDE,
	.program = &program };

static int
keep_row(void *cookie, uint16_t y, const uint16_t *pixels, uint16_t width)
{
	const struct eqml_region *r = cookie;

	memcpy(&screen[r == NULL][y][r == NULL ? 0 : r->x], pixels,
	    width * sizeof(*pixels));
	return 0;
}

static int
present(void *cookie, const struct eqml_scene *frame,
    const struct eqml_region *region)
{
	struct eqml_region copy = *region;
	uint16_t line[SIDE];

	(void)cookie;
	return eqml_render_region(frame, NULL, region, line, SIDE, keep_row,
	    &copy);
}

/* The changed parts must give the same picture as all of it. */
static void
check(struct eqml_ui *ui)
{
	uint16_t line[SIDE];

	assert(eqml_ui_present(ui, present, NULL) == 0);
	assert(eqml_render(eqml_ui_frame(ui), NULL, line, SIDE, keep_row,
	    NULL) == 0);
	assert(memcmp(screen[0], screen[1], sizeof(screen[0])) == 0);
}

static int32_t
top(struct eqml_ui *ui, size_t node)
{
	return eqml_ui_map(ui, node, ROOT, 0, 0).y;
}

static void
test_places(struct eqml_ui *ui)
{
	assert(top(ui, FIRST) == 10 && top(ui, SECOND) == 55);
	assert(top(ui, THIRD) == 80 && top(ui, TITLE) == 115);
	assert(top(ui, KNOB) == 115 + 22 + 5);
	assert(eqml_ui_map(ui, RIGHT, ROOT, 0, 0).x == 13);
	/* A hidden child takes no place, and a larger one more of it. */
	assert(eqml_ui_set_int(ui, 1, 0) == 0);
	assert(eqml_ui_set_int(ui, 0, 1) == 0);
	assert(top(ui, TITLE) == 90 && !eqml_ui_visible(ui, THIRD));
	check(ui);
	/* A round corner, and the end of the visible part. */
	assert(screen[0][10][5] == 1 && screen[0][10][30] == 0x1111);
	assert(screen[0][69][40] == 0x2222 && screen[0][70][40] == 1);
	assert(eqml_ui_set_int(ui, 1, 1) == 0 && eqml_ui_set_int(ui, 0, 0) == 0);
	assert(eqml_ui_set_int(ui, 2, 0) == -1 && errno == EINVAL);
	assert(top(ui, THIRD) == 80);
	/* Without a change there is nothing to compute. */
	updates = 0;
	assert(eqml_ui_set_int(ui, 0, 0) == 0 && top(ui, THIRD) == 80);
	assert(updates == 0);
}

static int32_t seen[3];

static void
chosen(void *cookie, const char *name)
{
	assert(strcmp(name, "chosen") == 0);
	for (size_t i = 0; i < 3; i++)
		seen[i] = eqml_ui_argument(cookie, i);
}

static void
test_flick(struct eqml_ui *ui)
{
	const int last = 40 + 5 + 20 + 5 + 30 + 5 + 22 + 5 + 10 - 60;
	uint64_t now = 1000;
	int before;

	eqml_ui_set_signal_handler(ui, chosen, ui);
	memset(events, 0, sizeof(events));
	assert(eqml_ui_pointer(ui, EQML_DOWN, 20, 40, 1, 0, now) == 1);
	check(ui);
	assert(screen[0][40][20] == 0xffff);
	assert(eqml_ui_pointer(ui, EQML_UP, 21, 41, 1, 0, now + 20) == 1);
	check(ui);
	assert(screen[0][40][20] == 0x1111 && events[EQML_CLICKED] == 1);
	assert(seen[0] == 7 && seen[1] == 16 && seen[2] == 0);
	assert(eqml_ui_argument(ui, 0) == 0);
	assert(eqml_ui_set_int(ui, 0, 0) == 0);

	/* The list takes the press, and the content follows the finger. */
	now += 1000;
	(void)eqml_ui_pointer(ui, EQML_DOWN, 20, 40, 1, 0, now);
	assert(eqml_ui_pointer(ui, EQML_MOVE, 20, 32, 0, 0, now += 16) == 0);
	assert(eqml_ui_pressed(ui, FIRST_AREA));
	assert(eqml_ui_pointer(ui, EQML_MOVE, 20, 28, 0, 0, now += 16) == 1);
	assert(!eqml_ui_pressed(ui, FIRST_AREA) && events[EQML_CANCELED] == 1);
	assert(eqml_ui_content_y(ui, LIST) == 0);
	assert(eqml_ui_pointer(ui, EQML_MOVE, 20, 18, 0, 0, now += 16) == 1);
	assert(eqml_ui_content_y(ui, LIST) == 10 && top(ui, FIRST) == 0);
	check(ui);
	assert(eqml_ui_bar_y(ui, LIST, 60) == (60 * 10 + 71) / 142);
	/* A slow end leaves it there. */
	assert(eqml_ui_pointer(ui, EQML_UP, 20, 18, 1, 0, now += 900) == 1);
	assert(eqml_ui_timeout(ui, now) == -1 && events[EQML_CLICKED] == 1);
	check(ui);

	/* A quick one continues, slows down and ends in time. */
	(void)eqml_ui_pointer(ui, EQML_DOWN, 20, 60, 1, 0, now);
	for (int y = 48; y >= 40; y -= 2)
		(void)eqml_ui_pointer(ui, EQML_MOVE, 20, y, 0, 0, now += 16);
	(void)eqml_ui_pointer(ui, EQML_UP, 20, 40, 1, 0, now);
	before = eqml_ui_content_y(ui, LIST);
	assert(before == 18 && eqml_ui_timeout(ui, now) == 16);
	assert(eqml_ui_tick(ui, now += 16) == 1);
	assert(eqml_ui_content_y(ui, LIST) > before);
	/* A touch stops it and clicks nothing. */
	(void)eqml_ui_pointer(ui, EQML_DOWN, 20, 20, 1, 0, now);
	before = eqml_ui_content_y(ui, LIST);
	(void)eqml_ui_pointer(ui, EQML_UP, 20, 20, 1, 0, now += 100);
	assert(eqml_ui_tick(ui, now += 500) == 0);
	assert(eqml_ui_content_y(ui, LIST) == before);
	assert(events[EQML_CLICKED] == 1);
	check(ui);

	/* The content ends at its end, also when it becomes smaller. */
	assert(eqml_ui_set_content_y(ui, LIST, 1000) == 0);
	assert(eqml_ui_content_y(ui, LIST) == last);
	check(ui);
	assert(eqml_ui_set_int(ui, 1, 0) == 0);
	assert(eqml_ui_content_y(ui, LIST) == last - 35);
	check(ui);
	assert(eqml_ui_set_int(ui, 1, 1) == 0);
	assert(eqml_ui_set_content_y(ui, LIST, -4) == 0);
	assert(eqml_ui_content_y(ui, LIST) == 0);
	assert(eqml_ui_set_content_y(ui, ROW, 0) == -1 && errno == EINVAL);
}

static void
test_slider(struct eqml_ui *ui)
{
	uint64_t now = 100000;
	int y;

	/* Outside the visible part nothing gets the finger. */
	memset(events, 0, sizeof(events));
	assert(eqml_ui_set_content_y(ui, LIST, 30) == 0);
	assert(top(ui, KNOB_AREA) == 112 - 0);
	assert(eqml_ui_set_content_y(ui, LIST, 1000) == 0);
	y = top(ui, KNOB_AREA) + 4;
	(void)eqml_ui_pointer(ui, EQML_DOWN, 10, y, 1, 0, now);
	assert(eqml_ui_pressed(ui, KNOB_AREA));
	(void)eqml_ui_pointer(ui, EQML_MOVE, 30, y - 30, 0, 0, now += 16);
	assert(eqml_ui_pressed(ui, KNOB_AREA));
	assert(events[EQML_POSITION_CHANGED] == 1);
	(void)eqml_ui_pointer(ui, EQML_MOVE, 10, y, 0, 0, now += 16);
	assert(eqml_ui_timeout(ui, now) == 68);
	assert(eqml_ui_tick(ui, now += 68) == 1);
	assert(events[EQML_PRESS_AND_HOLD] == 1);
	assert(eqml_ui_pointer(ui, EQML_CANCEL, 0, 0, 0, 0, now) == 1);
	assert(events[EQML_CANCELED] == 1);
	assert(eqml_ui_set_content_y(ui, LIST, 0) == 0);
	/* The root is behind the end of the list. */
	(void)eqml_ui_pointer(ui, EQML_DOWN, 10, 72, 1, 0, now);
	assert(!eqml_ui_pressed(ui, FIRST_AREA));
	(void)eqml_ui_pointer(ui, EQML_UP, 10, 72, 1, 0, now);
}

/* Any sequence of changes gives the picture of a new UI in that state. */
static void
test_random(struct eqml_ui *ui)
{
	uint32_t seed = 3;
	uint64_t now = 200000;
	int down = 0;

	for (int step = 0; step < 6000; step++) {
		int x, y;

		seed = seed * 1103515245U + 12345U;
		x = (int)(seed >> 8) % SIDE;
		y = (int)(seed >> 16) % SIDE;
		now += (seed >> 24) % 40;
		switch ((seed >> 20) % 8) {
		case 0:
			assert(eqml_ui_set_int(ui, 1, x & 1) == 0);
			break;
		case 1:
			assert(eqml_ui_set_int(ui, 0, x % 5) == 0);
			break;
		case 2:
			assert(eqml_ui_set_visible(ui, x & 1 ? LIST : TITLE,
			    y % 3 != 0) == 0);
			break;
		case 3:
			assert(eqml_ui_set_content_y(ui, LIST, y) == 0);
			break;
		case 4:
			assert(eqml_ui_tick(ui, now) != -1);
			break;
		default:
			assert(eqml_ui_pointer(ui, down ? x % 4 == 0 ? EQML_UP :
			    EQML_MOVE : EQML_DOWN, x, y, down && x % 4 != 0 ?
			    0 : 1, 0, now) != -1);
			down = down ? x % 4 != 0 : 1;
			break;
		}
		if (step % 2 == 0)
			check(ui);
	}
}

static void
test_strings(void)
{
	static const struct { const char *format, *value, *want; } args[] = {
		{ "%1 of %2", "3", "3 of %2" }, { "%2 of %3, %2", "x", "x of %3, x" },
		{ "100 % %0 %", "x", "100 % %0 %" }, { "%12%1", "%1", "%12%1" },
		{ "%99", "", "" }
	};
	char text[EQML_STRING_CAP], big[EQML_STRING_CAP];

	for (size_t i = 0; i < sizeof(args) / sizeof(args[0]); i++) {
		assert(eqml_string_arg(text, args[i].format, args[i].value) == 0);
		assert(strcmp(text, args[i].want) == 0);
	}
	memset(big, 'a', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	assert(eqml_string_arg(text, "%1", big) == 0);
	assert(eqml_string_arg(text, "%1.", big) == -1 && errno == E2BIG);
	assert(eqml_round_div(7, 2) == 4 && eqml_round_div(-7, 2) == -3);
	assert(eqml_floor_div(-7, 2) == -4 && eqml_floor_div(7, -2) == -4);
	assert(eqml_floor_div(6, -2) == -3 && eqml_round_div(5, 0) == 0);
	assert(eqml_round_div(5, -10) == 0 && eqml_round_div(-15, 10) == -1);
	assert(eqml_floor_div(INT64_C(1) << 40, 1) == INT32_MAX);
}

/* An area that goes with its drag target, and a press-and-hold that hides it. */
static int
hide_held(struct eqml_ui *ui, size_t node, enum eqml_signal signal,
    const struct eqml_mouse *mouse)
{
	(void)mouse;
	return signal == EQML_PRESS_AND_HOLD ?
	    eqml_ui_set_visible(ui, node, 0) : 0;
}

static void
test_hidden_drag(void)
{
	static const struct eqml_node drag[] = {
		{ .kind = EQML_NODE_RECT, .parent = -1, .width = SIDE,
		    .height = SIDE, PLAIN },
		{ .kind = EQML_NODE_AREA, .parent = 0, .width = 50, .height = 50,
		    .buttons = 1, .signals = 1U << EQML_PRESS_AND_HOLD,
		    .opacity_area = -1, .text_slot = -1, .content = -1,
		    .drag_target = 0, .drag_axes = 1, .min_x = -90, .max_x = 90 }
	};
	static const struct eqml_program held = { .nodes = drag,
	    .node_count = 2, .handler = hide_held };
	const struct eqml_scene held_scene = { .width = SIDE, .height = SIDE,
	    .program = &held };
	struct eqml_ui *ui = eqml_ui_create(&held_scene, NULL, NULL);

	assert(ui != NULL);
	assert(eqml_ui_pointer(ui, EQML_DOWN, 10, 10, 1, 0, 0) == 1);
	assert(eqml_ui_pointer(ui, EQML_MOVE, 30, 10, 0, 0, 100) != -1);
	assert(eqml_ui_pointer(ui, EQML_MOVE, 40, 10, 0, 0, 900) != -1);
	assert(!eqml_ui_pressed(ui, 1) && !eqml_ui_visible(ui, 1));
	assert(eqml_ui_pointer(ui, EQML_UP, 40, 10, 1, 0, 910) != -1);
	eqml_ui_destroy(ui);
}

/* The first binding makes the content lower, the second one asks where it is,
 * and only then does the bar know the new height. */
static int hide_first;

static int
shorten(struct eqml_ui *ui, unsigned int uses)
{
	if (hide_first && eqml_ui_set_visible(ui, FIRST, 0) == -1)
		return -1;
	if ((uses & EQML_USES_VALUE(1)) && eqml_ui_set_visible(ui, THIRD,
	    eqml_ui_int(ui, 1)) == -1)
		return -1;
	if ((uses & (EQML_USES_VALUE(1) | EQML_USES_SCROLL)) &&
	    eqml_ui_set_coordinate(ui, ROW, EQML_AXIS_X,
	    eqml_ui_content_y(ui, LIST), 0) == -1)
		return -1;
	return update(ui, uses & EQML_USES_SCROLL);
}

static void
test_nested_question(void)
{
	struct eqml_program short_program = program;
	const struct eqml_scene short_scene = { .width = SIDE, .height = SIDE,
	    .program = &short_program };
	struct eqml_ui *ui;
	int32_t y;

	short_program.update = shorten;
	ui = eqml_ui_create(&short_scene, NULL, NULL);
	assert(ui != NULL && eqml_ui_set_content_y(ui, LIST, 1000) == 0);
	check(ui);
	assert(eqml_ui_set_int(ui, 1, 0) == 0 && eqml_ui_timeout(ui, 0) == 0);
	assert(eqml_ui_tick(ui, 0) == 1);
	check(ui);
	y = eqml_ui_content_y(ui, LIST);
	assert(eqml_ui_coordinate(ui, ROW, EQML_AXIS_X) == y);
	assert(eqml_ui_coordinate(ui, BAR, EQML_AXIS_Y) ==
	    eqml_ui_bar_y(ui, LIST, 60));
	assert(eqml_ui_tick(ui, 0) == 0);
	/* A hidden area loses the finger in this case, too. */
	assert(eqml_ui_set_int(ui, 1, 1) == 0);
	assert(eqml_ui_set_content_y(ui, LIST, 0) == 0);
	(void)eqml_ui_pointer(ui, EQML_DOWN, 20, 20, 1, 0, 10);
	assert(eqml_ui_pressed(ui, FIRST_AREA));
	hide_first = 1;
	assert(eqml_ui_set_int(ui, 1, 0) == 0);
	check(ui);
	assert(!eqml_ui_pressed(ui, FIRST_AREA));
	eqml_ui_destroy(ui);
}

/* A binding that changes its own result gets one message and stops. */
static int loops;

static int
turn(struct eqml_ui *ui, unsigned int uses)
{
	return (uses & (EQML_USES_GEOMETRY | EQML_USES_START)) == 0 ? 0 :
	    eqml_ui_set_visible(ui, THIRD, !eqml_ui_visible(ui, THIRD));
}

static void
count_loop(void *cookie, const char *text)
{
	(void)cookie;
	loops += strcmp(text, "Binding loop detected") == 0;
}

static void
test_binding_loop(void)
{
	struct eqml_program endless = program;
	const struct eqml_scene scene_of_it = { .width = SIDE, .height = SIDE,
	    .program = &endless };
	struct eqml_ui *ui;

	endless.update = turn;
	ui = eqml_ui_create(&scene_of_it, count_loop, NULL);
	assert(ui != NULL && eqml_ui_frame(ui) != NULL && loops > 0);
	loops = 0;
	assert(eqml_ui_tick(ui, 0) == 0 && eqml_ui_timeout(ui, 0) != 0);
	assert(eqml_ui_frame(ui) != NULL && loops == 0);
	eqml_ui_destroy(ui);
}

/* A binding follows the place of a node, also during its movement. */
static int
follow_place(struct eqml_ui *ui, unsigned int uses)
{
	return (uses & (EQML_USES_PLACE | EQML_USES_GEOMETRY)) == 0 ? 0 :
	    eqml_ui_set_coordinate(ui, BAR, EQML_AXIS_X,
	    eqml_ui_coordinate(ui, ROW, EQML_AXIS_X) + 3, 0);
}

static void
test_place(void)
{
	struct eqml_program following = program;
	const struct eqml_scene scene_of_it = { .width = SIDE, .height = SIDE,
	    .program = &following };
	struct eqml_ui *ui;

	following.update = follow_place;
	ui = eqml_ui_create(&scene_of_it, NULL, NULL);
	assert(ui != NULL && eqml_ui_frame(ui) != NULL);
	assert(eqml_ui_set_coordinate(ui, ROW, EQML_AXIS_X, 40, 0) == 0);
	assert(eqml_ui_coordinate(ui, BAR, EQML_AXIS_X) == 43);
	assert(eqml_ui_tick(ui, 100) != -1);
	assert(eqml_ui_set_coordinate(ui, ROW, EQML_AXIS_X, 20, 100) == 0);
	assert(eqml_ui_tick(ui, 150) == 1);
	assert(eqml_ui_coordinate(ui, ROW, EQML_AXIS_X) == 30);
	assert(eqml_ui_coordinate(ui, BAR, EQML_AXIS_X) == 33);
	assert(eqml_ui_tick(ui, 200) == 1);
	assert(eqml_ui_coordinate(ui, BAR, EQML_AXIS_X) == 23);
	eqml_ui_destroy(ui);
}

/* A grid of three columns with a hidden child, and what follows its size. */
enum { G_ROOT, GRID, A, B, B_INNER, C, D, LABEL, FOLLOWS, G_NODES };

static int
follow(struct eqml_ui *ui, unsigned int uses)
{
	if ((uses & EQML_USES_GEOMETRY) && (eqml_ui_set_size(ui, FOLLOWS,
	    eqml_extent(eqml_ui_width(ui, GRID)),
	    eqml_extent(eqml_ui_height(ui, LABEL))) == -1 ||
	    eqml_ui_set_visible(ui, FOLLOWS, eqml_ui_visible(ui, C)) == -1))
		return -1;
	return 0;
}

static void
test_grid(void)
{
	static const struct eqml_node grid[G_NODES] = {
		[G_ROOT] = { .kind = EQML_NODE_RECT, .parent = -1, .width = SIDE,
		    .height = SIDE, PLAIN },
		[GRID] = { .kind = EQML_NODE_GRID, .parent = G_ROOT, .x = 2,
		    .columns = 3, .spacing = 5, PLAIN },
		[A] = { .kind = EQML_NODE_RECT, .parent = GRID, .width = 10,
		    .height = 8, .color = 1, PLAIN },
		[B] = { .kind = EQML_NODE_ITEM, .parent = GRID, .width = 20,
		    .height = 4, PLAIN },
		[B_INNER] = { .kind = EQML_NODE_RECT, .parent = B, .width = 20,
		    .height = 4, .color = 2, PLAIN },
		[C] = { .kind = EQML_NODE_RECT, .parent = GRID, .width = 6,
		    .height = 9, .color = 3, PLAIN },
		[D] = { .kind = EQML_NODE_RECT, .parent = GRID, .width = 14,
		    .height = 3, .color = 4, PLAIN },
		[LABEL] = { .kind = EQML_NODE_TEXT, .parent = G_ROOT, .y = 60,
		    .pixel_size = 8, .opacity_area = -1, .drag_target = -1,
		    .content = -1, .layout.wrap = EQML_WRAP },
		[FOLLOWS] = { .kind = EQML_NODE_RECT, .parent = G_ROOT, .y = 40,
		    .color = 5, PLAIN }
	};
	struct eqml_node wrong[G_NODES];
	struct eqml_program laid = { .nodes = grid, .node_count = G_NODES,
	    .string_count = 1, .update = follow };
	const struct eqml_scene grid_scene = { .width = SIDE, .height = SIDE,
	    .program = &laid };
	struct eqml_ui *ui = eqml_ui_create(&grid_scene, NULL, NULL);
	char text[600];

	assert(ui != NULL);
	check(ui);
	assert(eqml_ui_map(ui, D, G_ROOT, 0, 0).x == 2);
	assert(top(ui, D) == 9 + 5 && eqml_ui_width(ui, GRID) == 14 + 20 + 6 + 10);
	assert(eqml_ui_map(ui, B_INNER, G_ROOT, 0, 0).x == 2 + 14 + 5);
	assert(eqml_ui_width(ui, FOLLOWS) == 50 && eqml_ui_height(ui, GRID) == 17);
	/* Now one row is enough. */
	assert(eqml_ui_set_visible(ui, C, 0) == 0);
	assert(eqml_ui_map(ui, D, G_ROOT, 0, 0).x == 2 + 10 + 5 + 20 + 5);
	assert(!eqml_ui_visible(ui, FOLLOWS));
	check(ui);
	assert(eqml_ui_set_visible(ui, C, 1) == 0);
	/* Qt counts an empty column after a short row. */
	assert(eqml_ui_set_visible(ui, B, 0) == 0);
	assert(eqml_ui_set_visible(ui, D, 0) == 0);
	assert(eqml_ui_width(ui, GRID) == 10 + 5 + 6 + 5 + 0);
	/* A long text breaks at the new width, and a slot forgets the old one. */
	memset(text, 'x', sizeof(text) - 1);
	text[sizeof(text) - 1] = '\0';
	assert(eqml_ui_set(ui, 0, text) == 0);
	assert(eqml_ui_height(ui, LABEL) == 8);
	assert(eqml_ui_set_size(ui, LABEL, 45, 0) == 0);
	assert(eqml_ui_height(ui, FOLLOWS) == 66 * 9 + 8);
	assert(eqml_ui_set_size(ui, LABEL, 45, 3) == -1 && errno == EINVAL);
	assert(eqml_ui_set(ui, 0, eqml_ui_string(ui, 0) + 597) == 0);
	assert(strcmp(eqml_ui_string(ui, 0), "xx") == 0);
	for (size_t i = 2; i < 600; i++)
		assert(eqml_ui_string(ui, 0)[i] == '\0');
	check(ui);
	eqml_ui_destroy(ui);
	memcpy(wrong, grid, sizeof(wrong));
	wrong[GRID].columns = EQML_GRID_COLUMNS + 1;
	laid.nodes = wrong;
	assert(eqml_ui_create(&grid_scene, NULL, NULL) == NULL);
}

static struct eqml_ui *outer_ui;

static void
nested_signal(void *cookie, const char *name)
{
	const int32_t inner[] = { 9 };

	(void)cookie;
	if (strcmp(name, "outer") == 0) {
		eqml_ui_emit_values(outer_ui, "inner", inner, 1);
		assert(eqml_ui_argument(outer_ui, 0) == 5);
	} else {
		assert(eqml_ui_argument(outer_ui, 0) == 9);
	}
}

int
main(void)
{
	struct eqml_node wrong[NODES];
	struct eqml_program bad = program;
	const struct eqml_scene bad_scene = { .width = SIDE, .height = SIDE,
	    .program = &bad };
	struct eqml_ui *ui = eqml_ui_create(&scene, NULL, NULL);

	test_strings();
	assert(ui != NULL);
	check(ui);
	test_places(ui);
	test_flick(ui);
	test_slider(ui);
	test_random(ui);
	outer_ui = ui;
	eqml_ui_set_signal_handler(ui, nested_signal, NULL);
	eqml_ui_emit_values(ui, "outer", &(int32_t){ 5 }, 1);
	test_hidden_drag();
	test_nested_question();
	test_binding_loop();
	test_place();
	test_grid();
	eqml_ui_destroy(ui);

	memcpy(wrong, nodes, sizeof(wrong));
	wrong[LIST].content = NODES;
	bad.nodes = wrong;
	assert(eqml_ui_create(&bad_scene, NULL, NULL) == NULL && errno == EINVAL);
	return 0;
}
