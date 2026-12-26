/* SPDX-License-Identifier: BSD-2-Clause */
#include <assert.h>
#include <errno.h>
#include <stdint.h>

#include "eqml_input.h"

static int held, clicks, entered, exited;

static int
handle(struct eqml_ui *ui, size_t node, enum eqml_signal signal,
    const struct eqml_mouse *mouse)
{
	if (signal == EQML_ENTERED)
		++entered;
	if (signal == EQML_EXITED)
		++exited;
	if (signal == EQML_PRESS_AND_HOLD)
		++held;
	if (signal == EQML_CLICKED) {
		assert(node == 2 && mouse != NULL);
		++clicks;
		return eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X,
		    eqml_ui_coordinate(ui, 1, EQML_AXIS_X) + 50, 1000);
	}
	return 0;
}

static const struct eqml_node nodes[] = {
	{ .kind = EQML_NODE_RECT, .parent = -1, .width = 200, .height = 80,
	  .opacity_area = -1 },
	{ .kind = EQML_NODE_RECT, .parent = 0, .width = 20, .height = 20,
	  .opacity_area = -1 },
	{ .kind = EQML_NODE_AREA, .parent = 1, .width = 20, .height = 20,
	  .buttons = EQML_BUTTON_LEFT, .signals = 1U << EQML_PRESS_AND_HOLD, .hover = 1,
	  .drag_target = -1, .opacity_area = -1 },
	{ .kind = EQML_NODE_RECT, .parent = 1, .width = 2, .height = 2,
	  .anchors = EQML_HCENTER, .opacity_area = -1 }
};
static const struct eqml_program program = { .nodes = nodes, .node_count = 4, .handler = handle };
static const struct eqml_scene scene = { .width = 200, .height = 80, .program = &program };

static int32_t
x(struct eqml_ui *ui)
{
	return eqml_ui_coordinate(ui, 1, EQML_AXIS_X);
}

static void
click(struct eqml_ui *ui, int32_t px, uint64_t now)
{
	assert(eqml_ui_pointer(ui, EQML_DOWN, px, 5, EQML_BUTTON_LEFT, 0, now) == 1);
	assert(eqml_ui_pointer(ui, EQML_UP, px, 5, EQML_BUTTON_LEFT, 0, now) == 1);
}

static void
stationary_hover(void)
{
	struct eqml_ui *ui = eqml_ui_create(&scene, NULL, NULL);

	assert(ui != NULL);
	entered = exited = 0;
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 2, 50) == 0);
	assert(eqml_ui_tick(ui, 50) == 1 && entered == 0 && exited == 0);
	assert(eqml_ui_pointer(ui, EQML_MOVE, 5, 5, 0, 0, 50) == 1 && entered == 1);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 50, 100) == 0);
	assert(eqml_ui_tick(ui, 150) == 1 && entered == 1 && exited == 1);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 0, 100) == 0);
	assert(eqml_ui_tick(ui, 250) == 1 && entered == 2 && exited == 1);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 50, 0) == 0);
	assert(eqml_ui_timeout(ui, 250) == 0);
	assert(eqml_ui_tick(ui, 250) == 1 && exited == 2);
	assert(eqml_ui_pointer(ui, EQML_CANCEL, 5, 5, 0, 0, 250) == 0);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 0, 100) == 0);
	assert(eqml_ui_tick(ui, 350) == 1 && entered == 2);
	click(ui, 5, 350);
	assert(entered == 3 && exited == 3);
	assert(eqml_ui_tick(ui, 1350) == 1);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 0, 100) == 0);
	assert(eqml_ui_tick(ui, 1450) == 1 && entered == 3 && exited == 3);
	eqml_ui_destroy(ui);
}

/* Curve values from the formulas of Qt, at a quarter and at a half. */
static void
curves(void)
{
	static const struct { enum eqml_easing easing; int32_t quarter, half; }
	    cases[] = {
		{ EQML_LINEAR, 2500, 5000 }, { EQML_IN_QUAD, 625, 2500 },
		{ EQML_OUT_QUAD, 4375, 7500 }, { EQML_IN_OUT_QUAD, 1250, 5000 },
		{ EQML_IN_CUBIC, 156, 1250 }, { EQML_OUT_CUBIC, 5781, 8750 },
		{ EQML_IN_OUT_CUBIC, 625, 5000 }, { EQML_IN_SINE, 761, 2929 },
		{ EQML_OUT_SINE, 3827, 7071 }, { EQML_IN_OUT_SINE, 1464, 5000 },
		{ EQML_IN_BACK, -641, -877 }, { EQML_OUT_BACK, 8174, 10877 },
		{ EQML_IN_BOUNCE, 273, 2344 }, { EQML_OUT_BOUNCE, 4727, 7656 }
	};
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		struct eqml_ui *ui = eqml_ui_create(&scene, NULL, NULL);
		int32_t last;

		assert(ui != NULL && eqml_ui_tick(ui, 10) == 0);
		assert(eqml_ui_animate(ui, 1, EQML_AXIS_X, 10000, 1000,
		    cases[i].easing) == 0);
		assert(eqml_ui_tick(ui, 260) == 1);
		assert(x(ui) >= cases[i].quarter - 2 && x(ui) <= cases[i].quarter + 2);
		assert(eqml_ui_tick(ui, 510) == 1);
		assert(x(ui) >= cases[i].half - 2 && x(ui) <= cases[i].half + 2);
		assert(eqml_ui_tick(ui, 1009) == 1);
		last = x(ui);
		assert(last > 9800 && last <= 10040);
		assert(eqml_ui_tick(ui, 1010) >= 0 && x(ui) == 10000);
		assert(eqml_ui_timeout(ui, 1010) == -1);
		assert(eqml_ui_animate(ui, 1, EQML_AXIS_X, 0, 10,
		    EQML_OUT_BOUNCE + 1) == -1 && errno == EINVAL);
		assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_OPACITY, 0, 10) ==
		    -1 && errno == EINVAL);
		eqml_ui_destroy(ui);
	}
}

static uint8_t
transparency(struct eqml_ui *ui, size_t item)
{
	const struct eqml_scene *frame = eqml_ui_frame(ui);

	/* What nobody sees is not in the frame. */
	return frame->item_count <= 2 ? 255 : frame->items[item].transparency;
}

static void
declared_tracks(void)
{
	static const struct eqml_key there_and_back[] = {
		{ .to = 100, .duration = 100 }, { .duration = 50, .pause = 1 },
		{ .to = 20, .duration = 80 }
	};
	static const struct eqml_key fade[] = {
		{ .to = 255, .duration = 100, .easing = EQML_OUT_BACK }
	};
	static const struct eqml_key empty[] = { { .to = 1 } };
	struct eqml_track tracks[] = {
		{ .node = 1, .axis = EQML_AXIS_X, .keys = there_and_back, .key_count = 3 },
		{ .node = 1, .axis = EQML_AXIS_OPACITY, .has_from = 1, .loops = 2,
		  .keys = fade, .key_count = 1 }
	};
	struct eqml_program animated = { .nodes = nodes, .node_count = 4,
	    .tracks = tracks, .track_count = 2 };
	const struct eqml_scene view = { .width = 200, .height = 80,
	    .program = &animated };
	struct eqml_ui *ui = eqml_ui_create(&view, NULL, NULL);

	assert(ui != NULL && eqml_ui_timeout(ui, 5000) == 0);
	/* The first tick is the start: a late one skips nothing. */
	assert(eqml_ui_tick(ui, 5000) == 1 && x(ui) == 0 && transparency(ui, 1) == 255);
	/* The track owns the property. */
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 9, 0) == -1 && errno == EINVAL);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_Y, 0, 0) == 0);
	assert(eqml_ui_timeout(ui, 5000) == 16 && eqml_ui_timeout(ui, 5010) == 6);
	assert(eqml_ui_tick(ui, 5050) == 1 && x(ui) == 50);
	/* A child has the opacity of its parent, and 255 is the limit. */
	assert(transparency(ui, 1) == 0 && transparency(ui, 2) == 0);
	assert(eqml_ui_tick(ui, 5120) == 1 && x(ui) == 100);
	assert(eqml_ui_tick(ui, 5190) == 1 && x(ui) == 60);
	/* The next pass starts at the last value, not at the first one. */
	assert(eqml_ui_tick(ui, 5230) == 1 && x(ui) == 20);
	assert(transparency(ui, 1) == 0);
	assert(eqml_ui_tick(ui, 5280) == 1 && x(ui) == 60);
	assert(eqml_ui_timeout(ui, 5280) == 8);
	assert(eqml_ui_tick(ui, 5000 + UINT64_C(230) * 10000000 + 190) == 0);
	eqml_ui_destroy(ui);

	/* A hidden node and its children need no ticks, and then they are where
	 * the time puts them. */
	ui = eqml_ui_create(&view, NULL, NULL);
	assert(ui != NULL && eqml_ui_tick(ui, 1000) == 1);
	assert(eqml_ui_set_visible(ui, 0, 0) == 0);
	assert(eqml_ui_timeout(ui, 1000) == -1 && eqml_ui_tick(ui, 1050) == 0);
	assert(eqml_ui_set_visible(ui, 0, 1) == 0 && eqml_ui_timeout(ui, 1050) == 14);
	assert(eqml_ui_set_visible(ui, 1, 0) == 0 && eqml_ui_timeout(ui, 9999) == -1);
	assert(eqml_ui_set_visible(ui, 1, 1) == 0);
	assert(eqml_ui_tick(ui, 1000 + 230 * 20 + 50) == 1 && x(ui) == 60);
	eqml_ui_destroy(ui);

	/* A binding can follow a hidden node. */
	animated.reads_places = 1;
	ui = eqml_ui_create(&view, NULL, NULL);
	assert(ui != NULL && eqml_ui_tick(ui, 1000) == 1);
	assert(eqml_ui_set_visible(ui, 0, 0) == 0 && eqml_ui_timeout(ui, 1000) == 16);
	assert(eqml_ui_tick(ui, 1050) == 1);
	assert(eqml_ui_coordinate(ui, 1, EQML_AXIS_X) == 50);
	eqml_ui_destroy(ui);
	animated.reads_places = 0;

	/* A hidden finite track does not keep a visible one that is over. */
	tracks[0].loops = 1;
	tracks[1].node = 2;
	ui = eqml_ui_create(&view, NULL, NULL);
	assert(ui != NULL && eqml_ui_set_visible(ui, 2, 0) == 0);
	assert(eqml_ui_tick(ui, 1000) == 0 && eqml_ui_timeout(ui, 1000) == 16);
	tracks[1].loops = 0;
	assert(eqml_ui_tick(ui, 1230) == 1 && eqml_ui_timeout(ui, 1230) == -1);
	eqml_ui_destroy(ui);
	tracks[0].loops = 0;
	tracks[1].loops = 2;
	tracks[1].node = 1;

	/* Finite tracks end with their last value and need no more ticks. */
	tracks[0].loops = 1;
	ui = eqml_ui_create(&view, NULL, NULL);
	assert(ui != NULL && eqml_ui_tick(ui, 0) == 1);
	assert(eqml_ui_tick(ui, 9999) == 1 && x(ui) == 20 && transparency(ui, 1) == 0);
	assert(eqml_ui_timeout(ui, 9999) == -1 && eqml_ui_tick(ui, 20000) == 0);
	eqml_ui_destroy(ui);

	tracks[1].axis = EQML_AXIS_X;
	assert(eqml_ui_create(&view, NULL, NULL) == NULL && errno == EINVAL);
	tracks[1].axis = EQML_AXIS_OPACITY;
	tracks[1].from = 256;
	assert(eqml_ui_create(&view, NULL, NULL) == NULL && errno == EINVAL);
	tracks[1].from = 0;
	tracks[0].keys = empty;
	tracks[0].key_count = 1;
	assert(eqml_ui_create(&view, NULL, NULL) == NULL && errno == EINVAL);
	tracks[0].keys = there_and_back;
	tracks[0].node = 3; /* centered by an anchor */
	assert(eqml_ui_create(&view, NULL, NULL) == NULL && errno == EINVAL);
}

int
main(void)
{
	struct eqml_ui *ui = eqml_ui_create(&scene, NULL, NULL);
	struct eqml_ui *other = eqml_ui_create(&scene, NULL, NULL);
	const struct eqml_scene *frame;

	assert(ui != NULL && other != NULL);
	assert(eqml_ui_timeout(ui, 100) == -1);
	click(ui, 5, 100);
	assert(clicks == 1 && x(ui) == 0 && eqml_ui_timeout(ui, 100) == 16);
	assert(eqml_ui_timeout(ui, 116) == 0);
	assert(eqml_ui_tick(ui, 600) == 1 && x(ui) == 25);
	assert(eqml_ui_tick(ui, 599) == 0 && x(ui) == 25);
	frame = eqml_ui_frame(ui);
	assert(frame->items[1].data.rect.x == 25 && frame->items[2].data.rect.x == 34);
	assert(eqml_ui_map(ui, 2, 0, 0, 0).x == 25);
	assert(eqml_ui_pointer(ui, EQML_DOWN, 5, 5, EQML_BUTTON_LEFT, 0, 600) == 0);
	assert(!eqml_ui_pressed(ui, 2));
	click(ui, 30, 600);
	assert(clicks == 2 && x(ui) == 25);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_Y, 40, 500) == 0);
	assert(eqml_ui_tick(ui, 850) == 1 && x(ui) == 38);
	assert(eqml_ui_coordinate(ui, 1, EQML_AXIS_Y) == 20);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 75, 1000) == 0);
	assert(eqml_ui_tick(ui, 1600) == 1 && x(ui) == 75);
	assert(eqml_ui_coordinate(ui, 1, EQML_AXIS_Y) == 40);
	assert(eqml_ui_timeout(ui, 1600) == -1 && eqml_ui_tick(ui, 4000) == 0);
	assert(x(other) == 0 && eqml_ui_timeout(other, 4000) == -1);
	/* Two timers expire together, even after a late first sample. */
	assert(eqml_ui_pointer(ui, EQML_DOWN, 80, 45, EQML_BUTTON_LEFT, 0, 4000) == 1);
	assert(eqml_ui_set_coordinate(ui, 3, EQML_AXIS_Y, 5, 800) == 0);
	assert(eqml_ui_tick(ui, 4800) == 1 && held == 1);
	assert(eqml_ui_coordinate(ui, 3, EQML_AXIS_Y) == 5);
	assert(eqml_ui_timeout(ui, 4800) == -1);
	assert(eqml_ui_pointer(ui, EQML_CANCEL, 0, 0, 0, 0, 4800) == 1);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 76, 100) == 0);
	assert(eqml_ui_tick(ui, 4899) == 1 && x(ui) == 76);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_X, 76, 100) == 0);
	assert(eqml_ui_timeout(ui, 4899) == 1);
	assert(eqml_ui_tick(ui, 4900) == 0 && eqml_ui_timeout(ui, 4900) == -1);

	/* A moving area leaves the stationary finger before the hold expires. */
	assert(eqml_ui_pointer(other, EQML_DOWN, 5, 5, EQML_BUTTON_LEFT, 0, 50) == 1);
	assert(eqml_ui_set_coordinate(other, 1, EQML_AXIS_X, 100, 810) == 0);
	assert(eqml_ui_tick(other, 849) == 1 && !eqml_ui_contains_press(other, 2));
	assert(eqml_ui_timeout(other, 849) == 1);
	assert(eqml_ui_tick(other, 850) >= 0 && held == 1);
	assert(eqml_ui_timeout(other, 859) == 1);
	assert(eqml_ui_tick(other, 860) >= 0 && eqml_ui_timeout(other, 860) == -1);
	assert(eqml_ui_pointer(other, EQML_CANCEL, 0, 0, 0, 0, 900) == 1);

	assert(eqml_ui_set_coordinate(other, 1, EQML_AXIS_X, INT32_MIN, 0) == 0);
	assert(eqml_ui_set_coordinate(other, 1, EQML_AXIS_X, INT32_MAX, UINT32_MAX) == 0);
	assert(eqml_ui_tick(other, UINT64_C(900) + INT32_MAX) == 1 && x(other) == -1);
	assert(eqml_ui_tick(other, UINT64_C(900) + UINT32_MAX) == 1 && x(other) == INT32_MAX);
	assert(eqml_ui_set_coordinate(other, 1, EQML_AXIS_X, INT32_MIN, 100) == 0);
	assert(eqml_ui_set_coordinate(other, 1, EQML_AXIS_X, -7, 0) == 0);
	assert(x(other) == -7 && eqml_ui_timeout(other, UINT64_MAX) == -1);
	assert(eqml_ui_tick(other, UINT64_MAX - 3) == 0);
	assert(eqml_ui_set_coordinate(other, 1, EQML_AXIS_X, -5, 3) == 0);
	assert(eqml_ui_timeout(other, UINT64_MAX - 1) == 1);
	assert(eqml_ui_tick(other, UINT64_MAX) == 1 && x(other) == -5);
	assert(eqml_ui_timeout(other, UINT64_MAX) == -1);
	assert(eqml_ui_coordinate(other, 3, EQML_AXIS_X) == 9);
	assert(eqml_ui_set_coordinate(other, 3, EQML_AXIS_X, 6, 1) == -1 && errno == EINVAL);
	assert(eqml_ui_set_coordinate(other, 4, EQML_AXIS_Y, 6, 1) == -1 && errno == EINVAL);
	assert(eqml_ui_set_coordinate(ui, 1, EQML_AXIS_Y, 15, 20) == 0);
	eqml_ui_destroy(ui);
	eqml_ui_destroy(other);
	stationary_hover();
	curves();
	declared_tracks();
	return 0;
}
