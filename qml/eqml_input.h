/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef EQML_INPUT_H
#define EQML_INPUT_H

#include "eqml.h"

#define EQML_STRING_CAP 256

enum eqml_signal {
	EQML_ENTERED, EQML_EXITED, EQML_PRESSED, EQML_RELEASED, EQML_CLICKED,
	EQML_DOUBLE_CLICKED, EQML_PRESS_AND_HOLD, EQML_TEXT_CHANGED,
	EQML_POSITION_CHANGED, EQML_CANCELED
};

#define EQML_BUTTON_LEFT (1U << 0)
#define EQML_BUTTON_RIGHT (1U << 1)
#define EQML_BUTTON_MIDDLE (1U << 2)
#define EQML_BUTTON_BACK (1U << 3)
#define EQML_BUTTON_FORWARD (1U << 4)
#define EQML_BUTTON_TASK (1U << 5)
#define EQML_BUTTON_EXTRA4 (1U << 6)
#define EQML_BUTTON_EXTRA5 (1U << 7)
#define EQML_BUTTON_EXTRA6 (1U << 8)
#define EQML_BUTTON_EXTRA7 (1U << 9)
#define EQML_BUTTON_EXTRA8 (1U << 10)
#define EQML_BUTTON_EXTRA9 (1U << 11)
#define EQML_BUTTON_EXTRA10 (1U << 12)
#define EQML_BUTTON_EXTRA11 (1U << 13)
#define EQML_BUTTON_EXTRA12 (1U << 14)
#define EQML_BUTTON_EXTRA13 (1U << 15)
#define EQML_BUTTON_EXTRA14 (1U << 16)
#define EQML_BUTTON_EXTRA15 (1U << 17)
#define EQML_BUTTON_EXTRA16 (1U << 18)
#define EQML_BUTTON_EXTRA17 (1U << 19)
#define EQML_BUTTON_EXTRA18 (1U << 20)
#define EQML_BUTTON_EXTRA19 (1U << 21)
#define EQML_BUTTON_EXTRA20 (1U << 22)
#define EQML_BUTTON_EXTRA21 (1U << 23)
#define EQML_BUTTON_EXTRA22 (1U << 24)
#define EQML_BUTTON_EXTRA23 (1U << 25)
#define EQML_BUTTON_EXTRA24 (1U << 26)
#define EQML_BUTTON_ALL 0x07ffffffU
#define EQML_MODIFIER_SHIFT (1U << 25)

enum eqml_phase { EQML_DOWN, EQML_MOVE, EQML_UP, EQML_CANCEL };
enum eqml_axis { EQML_AXIS_X, EQML_AXIS_Y, EQML_AXIS_OPACITY };
/* The curves of the QML Easing types with the same names. */
enum eqml_easing {
	EQML_LINEAR,
	EQML_IN_QUAD, EQML_OUT_QUAD, EQML_IN_OUT_QUAD,
	EQML_IN_CUBIC, EQML_OUT_CUBIC, EQML_IN_OUT_CUBIC,
	EQML_IN_SINE, EQML_OUT_SINE, EQML_IN_OUT_SINE,
	EQML_IN_BACK, EQML_OUT_BACK, EQML_IN_BOUNCE, EQML_OUT_BOUNCE
};
enum eqml_edge { EQML_EDGE_NONE, EQML_EDGE_TOP, EQML_EDGE_BOTTOM };
/* A column, a row or a grid places its visible children and takes their size. A
 * flickable shows a part of its children, which the finger moves up and down. */
enum eqml_node_kind { EQML_NODE_RECT, EQML_NODE_TEXT, EQML_NODE_AREA,
	EQML_NODE_ITEM, EQML_NODE_IMAGE, EQML_NODE_COLUMN, EQML_NODE_ROW,
	EQML_NODE_FLICKABLE, EQML_NODE_GRID };

struct eqml_point { int32_t x, y; };

struct eqml_mouse {
	int32_t x, y;
	uint32_t button, modifiers;
	int is_click, was_held;
};

/* Parent-first nodes in paint order. -1 denotes an absent parent,
 * text slot, opacity source or drag target. x/y are parent-relative.
 * A bottom anchor may refer forward to a sibling. String indices address
 * per-instance storage shared with the generated handler.
 */
struct eqml_node {
	uint8_t kind;		/* enum eqml_node_kind */
	uint8_t bottom_edge;	/* enum eqml_edge */
	uint8_t pixel_size, anchors;
	uint8_t pressed_transparency, transparency, hidden;
	uint8_t hover, drag_axes;
	uint8_t clip;		/* children show only inside this node */
	uint8_t keep_press;	/* a flickable does not take the press */
	int16_t parent, bottom_target, text_slot, opacity_area, drag_target;
	/* The content of a flickable is as high as this node, if it is not -1, and
	 * this number of pixels. */
	int16_t content;
	uint16_t content_height;
	uint16_t width, height, color;
	uint16_t radius;	/* of a rectangle */
	uint16_t spacing;	/* of a column, a row or a grid */
	uint16_t columns;	/* of a grid, up to EQML_GRID_COLUMNS */
	uint16_t hold_ms;	/* before EQML_PRESS_AND_HOLD, or 0: 800 */
	uint16_t signals;	/* a bit for each enum eqml_signal */
	int16_t bottom_margin;
	int16_t min_x, max_x, min_y, max_y;	/* of a drag */
	int32_t x, y;
	uint32_t buttons;
	const struct eqml_bitmap *bitmap;
	const char *text;
	const char *context;	/* not NULL: translate the text */
	const char *disambiguation;
	struct eqml_layout layout;	/* of a text */
};

#define EQML_GRID_COLUMNS 32

/* One step of a track. A pause holds the current value and ignores "to". */
struct eqml_key {
	int32_t to;
	uint32_t duration; /* milliseconds */
	enum eqml_easing easing;
	uint8_t pause;
};

/*
 * A declared animation that runs from the first tick. It owns its property.
 * An opacity is 0 through 255. A pass starts at "from", or at the current
 * value without has_from. Zero loops repeat the keys without an end.
 */
struct eqml_track {
	size_t node;
	enum eqml_axis axis;
	int32_t from;
	uint8_t has_from;
	uint32_t loops;
	const struct eqml_key *keys;
	size_t key_count;
};

/* Math.floor(a / b) and Math.round(a / b), and zero for a division by zero. */
static inline int32_t
eqml_floor_div(int64_t a, int64_t b)
{
	const int64_t q = b == 0 ? 0 : a / b - (a % b != 0 && (a < 0) != (b < 0));

	return q > INT32_MAX ? INT32_MAX : q < INT32_MIN ? INT32_MIN : (int32_t)q;
}

static inline int32_t
eqml_round_div(int64_t a, int64_t b)
{
	return eqml_floor_div(2 * a + b, 2 * b);
}

/* The number of pixels for a size. */
static inline uint16_t
eqml_extent(int32_t size)
{
	return size < 0 ? 0 : size > UINT16_MAX ? UINT16_MAX : (uint16_t)size;
}

struct eqml_ui;
struct eqml_program {
	const struct eqml_node *nodes;
	size_t node_count, string_count;
	int (*handler)(struct eqml_ui *, size_t, enum eqml_signal,
	    const struct eqml_mouse *);
	const struct eqml_track *tracks;
	size_t track_count;
	/* The first texts of the slots, or NULL. */
	const char *const *texts;
	/* The integer, boolean and color properties. The string ones have slots. */
	const int32_t *ints;
	size_t int_count;
	/* Compute the bindings that use something from this mask. */
	int (*update)(struct eqml_ui *, unsigned int);
	/* Set if a binding, a handler or an anchor to a sibling uses a place.
	 * The tracks of hidden nodes then go on, as in Qt. */
	int reads_places;
};
#define EQML_USES_START 1U	/* only before the first picture */
#define EQML_USES_PRESS 2U
#define EQML_USES_SCROLL 4U
#define EQML_USES_LANGUAGE 8U
#define EQML_USES_GEOMETRY 16U
#define EQML_USES_PLACE 32U
/* The property or the slot with this index. Some of them share a bit. */
#define EQML_USES_VALUE(index) (1U << (6 + (index) % 26))
#define EQML_USES_ALL UINT32_MAX

/* Immutable compiled input is borrowed for the lifetime of the instance.
 * The caller presents the borrowed flat frame before its next UI update.
 */
struct eqml_ui *eqml_ui_create(const struct eqml_scene *,
    void (*)(void *, const char *), void *);
void eqml_ui_destroy(struct eqml_ui *);
const struct eqml_scene *eqml_ui_frame(struct eqml_ui *);
typedef int (*eqml_present_fn)(void *, const struct eqml_scene *, const struct eqml_region *);
/* Present accumulated scene damage synchronously, with one callback for each
 * of at most eight regions. The callback borrows the frame and region until it
 * returns and must not update or destroy this UI. Return 0 or -1 with errno.
 * A failure keeps that region and the unpainted ones pending. */
int eqml_ui_present(struct eqml_ui *, eqml_present_fn, void *);
int eqml_ui_pointer(struct eqml_ui *, enum eqml_phase, int32_t, int32_t,
    uint32_t, uint32_t, uint64_t);
int eqml_ui_tick(struct eqml_ui *, uint64_t);
int eqml_ui_timeout(const struct eqml_ui *, uint64_t);
/* The present place of a node in its parent. */
int32_t eqml_ui_coordinate(struct eqml_ui *, size_t, enum eqml_axis);
int eqml_ui_set_coordinate(struct eqml_ui *, size_t, enum eqml_axis, int32_t,
    uint32_t);
/* As eqml_ui_set_coordinate(), with a curve other than EQML_LINEAR. */
int eqml_ui_animate(struct eqml_ui *, size_t, enum eqml_axis, int32_t,
    uint32_t, enum eqml_easing);
/* Replace one image at its compiled dimensions, or restore it with NULL.
 * The UI borrows the descriptor and arrays until replacement or destruction.
 * Call again after updating pixels in place to invalidate their visible area. */
int eqml_ui_set_bitmap(struct eqml_ui *, size_t, const struct eqml_bitmap *);
/* Visibility is inherited. Setting a node changes only its explicit value. */
int eqml_ui_visible(struct eqml_ui *, size_t);
int eqml_ui_set_visible(struct eqml_ui *, size_t, int);
int eqml_ui_contains_press(struct eqml_ui *, size_t);
int eqml_ui_pressed(struct eqml_ui *, size_t);
/* The present size of a node. */
int32_t eqml_ui_width(struct eqml_ui *, size_t);
int32_t eqml_ui_height(struct eqml_ui *, size_t);
/* The size of a rectangle, an item, an area or a flickable, or the width of a
 * text, where zero is that of its longest line. The color of a rectangle or
 * a text. */
int eqml_ui_set_size(struct eqml_ui *, size_t, uint16_t width, uint16_t height);
int eqml_ui_set_color(struct eqml_ui *, size_t, uint16_t);
/* Show a constant text or one from eqml_translate(), without a copy. */
int eqml_ui_set_label(struct eqml_ui *, size_t, const char *);
/* The properties. The bindings of the scene follow before the next picture, the
 * next input or the next question about the scene. */
int32_t eqml_ui_int(const struct eqml_ui *, size_t);
int eqml_ui_set_int(struct eqml_ui *, size_t, int32_t);
/* The pixels of a flickable above the visible part. A new value stops the
 * movement, and stays between zero and the end of the content. */
int32_t eqml_ui_content_y(struct eqml_ui *, size_t);
int eqml_ui_set_content_y(struct eqml_ui *, size_t, int32_t);
/* visibleArea of a flickable for a scroll bar of this length: its first pixel
 * and its size. */
int32_t eqml_ui_bar_y(struct eqml_ui *, size_t, int32_t length);
int32_t eqml_ui_bar_height(struct eqml_ui *, size_t, int32_t length);
/* The movement in pixels that is not a click any more, as
 * QStyleHints::setStartDragDistance(). It is 10 at first. */
void eqml_ui_set_drag_distance(struct eqml_ui *, uint16_t);
/* A text of a slot stays valid until the next one. It has at most 4095 bytes. */
const char *eqml_ui_string(const struct eqml_ui *, size_t);
int eqml_string_copy(char dest[EQML_STRING_CAP], const char *src);
/* As QString::arg(): put the value in all places of the lowest %1 to %99. */
int eqml_string_arg(char dest[EQML_STRING_CAP], const char *format,
    const char *value);
int eqml_ui_set(struct eqml_ui *, size_t, const char *);
/* Select a language as eqml_select_language(), and show it. */
int eqml_ui_set_language(struct eqml_ui *, const char *);
/* Show the texts of qsTr() in the language of eqml_set_language(), as
 * QQmlEngine::retranslate(). A text that a handler or the application has set
 * does not change. */
int eqml_ui_retranslate(struct eqml_ui *);
void eqml_ui_log(struct eqml_ui *, const char *);
/* Compiled QML signals are delivered synchronously to the application.
 * Pass NULL to disconnect. The UI borrows the context until disconnected. */
void eqml_ui_set_signal_handler(struct eqml_ui *, void (*)(void *, const char *),
    void *);
void eqml_ui_emit(struct eqml_ui *, const char *);
/* A signal with integers. The callback reads them with eqml_ui_argument(), which
 * is zero for one that the signal does not have. */
void eqml_ui_emit_values(struct eqml_ui *, const char *, const int32_t *, size_t);
int32_t eqml_ui_argument(const struct eqml_ui *, size_t);
struct eqml_point eqml_ui_map(struct eqml_ui *, size_t, size_t,
    int32_t, int32_t);

#endif
