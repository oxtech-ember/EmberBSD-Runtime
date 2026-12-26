# EmberBSD QML scene renderer

This directory implements `EQML_SCENE_ABI 11`, the small target-side runtime
contract for compiled static scenes and opt-in interactive scenes. The SDK compiler owns QML
parsing and emits a C translation unit defining `const struct eqml_scene
eqml_app` (or another selected public symbol). Runtime does not parse QML or
allocate the application's model values.

## Scene and model

`struct eqml_scene` contains a fixed RGB565 background, an ordered array of
`struct eqml_item`, and integer properties. Items can be rectangles, text,
or images. The compiler supplies them in paint order. Later items cover
earlier ones according to their opacity.

The SDK compiler emits items with designated initializers such as:

```c
{ .kind = EQML_RECT, .data.rect = {
    .x = 12, .y = 8, .width = 80, .height = 24, .color = 0x1234
} }
```

and:

```c
{ .kind = EQML_TEXT, .data.text = {
    .prefix = "Temperature: ", .suffix = " C", .binding = 0,
    .x = 16, .y = 12, .parent_width = 80, .parent_height = 24,
    .color = 0xffff, .pixel_size = 14, .anchors = EQML_HCENTER
} }
```

Coordinates are signed absolute pixel coordinates. Rectangle extents use
unsigned width and height; pixels outside the scene are clipped, and a
zero-width or zero-height rectangle is a valid no-op. The compiler flattens
nested item origins and QML paint order. For each centered text axis, `x` or
`y` is the absolute origin of its anchor parent and the renderer adds the
center offset calculated from `parent_width` or `parent_height`. On an
uncentered axis the coordinate is the absolute top-left position. Parent
extents may be zero.

The application allocates one `int32_t` value per property and initializes it
from each property's `.initial` value. Pass that array as a `const int32_t *`
to render; to update a bound label, change the application value and render
again. A text item with `binding == -1` displays its `prefix` as a literal
(`suffix` is ignored). A nonnegative binding is a property index; the renderer
displays `prefix`, the signed base-10 value, then `suffix`. `INT32_MIN` is
supported.

Text is UTF-8 without control characters other than a new line. An item with a
`layout` can have a font, a box with word wrap, an alignment, a distance of the
lines, a limit of lines and dots at the end of a long line. These are the
properties of the QML type `Text`. A `struct eqml_font` has one size of a font
with 16 shades for a pixel, and the SDK makes it from a font file. Kerning and
ligatures are not supported. `eqml_text_draw()` draws a text into a picture of
the application, for example into a bitmap for `eqml_ui_set_bitmap()`.

Without a font the renderer uses its bitmap font. It has printable ASCII, the Russian letters and the signs `«»–—…°·`. Another
letter appears as `?`. A wrong UTF-8 sequence is an error (`EILSEQ`).
Each literal part (`prefix` or `suffix`) is limited to 4096 bytes. Per-item transparency blends the source into the RGB565 scanline. The scene background is solid. Items paint in array
order, so later items cover earlier ones. Pixels outside the scene are clipped.
The static rendering path requires only caller-owned scratch space.

Text `pixel_size` is the square glyph height and width, from 7 through 64
pixels. The 8×8 source bitmap is scaled with center-sampled nearest-neighbour
mapping for sizes 8–64. At size 7 each output pixel ORs the source pixel(s) in
its proportional 8-to-7 interval, preserving narrow marks and all source
edges. Character spacing is `ceil(pixel_size / 8)` pixels. On an uncentered
axis, `x` or `y` is the absolute top-left position. On a centered axis it is
the absolute parent origin plus the compiler-flattened offset, and the renderer
adds the center offset based on the corresponding parent extent. Center
positions use C integer division (truncation toward zero). `EQML_HCENTER` and
`EQML_VCENTER` may be combined.

`eqml_render()` validates the scene and item kinds before its first callback
and returns 0 on success or -1 with `errno` set on failure. It calls the
supplied row writer once per scene row in increasing order. The callback
borrows the RGB565 row only until returning; it returns 0 or -1 with `errno`
set. The renderer uses a caller-owned line buffer and fixed-size per-text
formatting state. It formats bound text only for rows intersecting that item
and does not allocate a framebuffer or heap memory.

A rectangle can have round corners (`radius`), with 16 samples for a pixel at the
edge. `clip` of an item limits it to a part of the scene.

Opaque rectangles and the background are filled with 32-bit writes. If an
opaque rectangle or an opaque image covers the full width of the region on a
row, the renderer does not draw the background and the earlier items on that
row. Before the first row it lists up to 64 visible items that touch the region
and looks only at these. The pixels are the same as with item-by-item painting.

### Kerning

A font of the SDK can have a table with the distances between its letters. Each
letter has a class as the left and one as the right letter of a pair, and the table
has 1/16 pixel for each two classes. Without the table each letter only has its
advance.

### Translations

A label with a `context` shows the text that `eqml_translate()` finds for it:
the one of the language that the application selected with
`eqml_set_language()`, or the label itself. The tables come from the TS files of
Qt Linguist, see
[Translations](https://github.com/oxtech-ember/EmberBSD-SDK/blob/main/docs/qml.md#translations).
A label with `context` and an empty name uses an id for its text.
`eqml_translate_count()` puts a number in place of `%n` and selects the plural
form. `eqml_language()` gives the selected language, and
`eqml_select_language()` selects another one of the same tables. The selection
is for the full program, and the program sets it from the UI thread.
`eqml_ui_retranslate()` updates a running UI.

### Compiled images

An `EQML_IMAGE` places an immutable bitmap at a signed scene position.
The renderer copies row-major RGB565 pixels at their native size, clipping to
the requested region. An optional byte per pixel supplies straight alpha,
from 0 (transparent) to 255 (opaque), which multiplies the item's opacity.
The descriptor carries both array lengths. Keep the arrays alive for the
scene's lifetime. Interactive `EQML_NODE_IMAGE` nodes use the same bitmap,
with matching node and bitmap dimensions, and participate in placement,
visibility and damage tracking. Applications can call
`eqml_ui_set_bitmap()` on the UI thread to display a captured image of the
same dimensions. The instance borrows the descriptor and pixels until the
next successful replacement or destruction. Calling the setter after editing
pixels in place redraws the visible bounds. Passing NULL restores the compiled
image. Asset decoding belongs to the host compiler.

An image with at most 256 colors can be packed (`--pack-images` of the SDK
compiler). Each row is a sequence of runs of palette indexes, thus the renderer
reads a row without memory for the full image, and
`eqml_wsdisplay_accelerate()` unpacks into the memory of the pixel processor.
Use this if the program must be small. If the CPU draws, a packed image takes
more time than a plain one. Alpha is not packed. `eqml_bitmap_read()` reads
pixels of both types; `pixels` is NULL in a packed one.

## Interactive scenes

The compiler emits parent-first node descriptors and C callbacks for the
supported QML handlers. Link `eqml_input.c` when the scene has a `program`.
`eqml_ui_create()` allocates one instance, its node placements, draw list and
string slots. A scene has at most 2048 nodes and 1024 slots. Each slot
holds up to 4095 bytes of UTF-8 and takes only the memory of its text. The old text
is cleared before the Runtime frees it. Destroy the instance with
`eqml_ui_destroy()`. It owns neither the input device nor the display.

An application can register a callback with `eqml_ui_set_signal_handler()`
to receive named signals from QML. `eqml_ui_argument()` gives the integers of a
signal during the callback. The callback runs on the
event-loop thread. It can queue work for that loop and its context must
remain valid while registered. The logging callback handles diagnostic text.

### Properties and bindings

A scene can have integer, boolean and color properties, and string ones, which
are slots. The application writes them with `eqml_ui_set_int()` and
`eqml_ui_set()`. The compiler puts all expressions that use a property, a press,
a flickable, the language or the place, the size and the visibility of a node
into one function (`update`). The Runtime calls it before the next picture, the
next input or the next question about the scene, and only for what changed. An
expression sets a node with the same functions that the application has:
`eqml_ui_set_visible()`, `eqml_ui_set_color()`, `eqml_ui_set_size()`,
`eqml_ui_set_label()`, `eqml_ui_animate()`. After a change of a size the Runtime
computes the places and the dependent expressions again. If they still change
after eight times, it writes "Binding loop detected" to the log and continues,
as Qt. Do not use these functions for a node that has a binding for the same
thing.

### Columns, rows and lists

An `EQML_NODE_COLUMN` or `EQML_NODE_ROW` places its children one after the other
and takes their size. An `EQML_NODE_GRID` places them in `columns` columns, each
with the size of its largest child. A hidden child, or one without a size, takes
no place. The Runtime computes this again after a change of a size, a text or a
visibility.

`clip` of a node limits what its children show, and where they get input.

An `EQML_NODE_FLICKABLE` shows a part of its content, which moves up and down with
the finger. A press goes to the area under the finger first. After a movement of
10 pixels (`eqml_ui_set_drag_distance()`) the flickable takes it: the area gets
`EQML_CANCELED` and no click. An area with `keep_press` keeps it, for example a
slider. After a quick lift the content continues and slows down, with the speeds of
Qt Quick: at most 2500 pixels per second, and 1500 less each second. It stops at
its ends. A touch during this time stops it and does nothing else.
`eqml_ui_content_y()` and `eqml_ui_set_content_y()` read and write the place, and
`eqml_ui_bar_y()` and `eqml_ui_bar_height()` give a scroll bar.

A frame leaves out hidden nodes together with all that is in them, so that many
hidden pages cost little.

### Nodes

An `EQML_NODE_ITEM` groups children and contributes geometry without painting.
Opacity multiplies through the parent chain. A fully transparent MouseArea
can still receive input. Explicit visibility is per instance.
`eqml_ui_visible()` reads effective visibility, including ancestors.
`eqml_ui_set_visible()` changes the local property. Hiding a subtree repaints
its old bounds and releases its pointer grab. Children keep their own visibility
when an ancestor is shown again.

Feed single-contact press, move, release and cancellation to `eqml_ui_pointer()`
in viewport pixels. Use a single monotonic clock in milliseconds for that
operation, `eqml_ui_timeout()` and `eqml_ui_tick()`. A timeout of -1 means no
timer is pending. A pointer or tick result of 1 requests redraw, 0 leaves
the frame as is, and -1 reports an error through `errno`. The single-contact
profile ends hover on lift. It supports bounded, smoothed drag, a 10-pixel
motion threshold, double tap within 400 ms, and an 800-ms hold (`hold_ms` of a
node changes it). The program
selects which handlers receive those gestures. Map physical screen coordinates
to the viewport before dispatch, including while dragging off its edge.

`eqml_ui_frame()` resolves anchors and text properties and returns an
instance-owned draw list for `eqml_render(frame, NULL, ...)`. Consume it
before the next update. The RGB565 renderer is shared with static scenes.
The input instance stores geometry and labels; it allocates no pixel
framebuffer. The text uses a compact bitmap cell and the SDK translates
the supported event expressions to C at build time. This profile handles
one primary contact, fixed viewport dimensions and untransformed items.

### Animated coordinates

For a compiled linear `Behavior on x` or `Behavior on y`, a handler reads
the current local integer position with `eqml_ui_coordinate()`. It writes
the target and the declared duration in milliseconds with
`eqml_ui_set_coordinate()`. A duration of zero applies the value immediately.
`eqml_ui_animate()` also takes one of the `eqml_easing` curves, which have the
formulas of the QML `Easing` types. They use integer arithmetic.
An anchor controls its own axis, and a write to that axis fails with `EINVAL`.
An invalid read returns zero and sets `errno` to `EINVAL`.

Each UI instance owns at most one animation per node and axis. A new target
starts at the current position. Repeating the target preserves the finish
time. A write of the current position stops motion. Starting an animation
allocates one record. Completion, cancellation of that coordinate or UI
destruction frees it. Reading, presenting and sampling need no new storage.

The event loop calls `eqml_ui_tick(ui, now_ms)` to sample elapsed time.
Pointer dispatch also samples before hit testing. For a write made outside
a handler, first pass the current monotonic time to `eqml_ui_tick()`.
Sampling interpolates each coordinate to the nearest integer, rounds a tie
away from zero and sets the exact target at the end. The same placements
drive the renderer, coordinate mapping and pointer hit testing.
Moving a hover-enabled area under or away from a stationary pointer
delivers the corresponding enter or exit signal. Touch release and
cancellation end the pointer position used for hover. An immediate coordinate
write with a live pointer schedules this check for the next tick.
`eqml_ui_timeout()` returns the time to the earliest animation sample or
press-and-hold deadline. The animation requests samples at 16 ms intervals
and at the exact final deadline. A late sample advances directly to the
current time. The timeout returns to -1 once all pending work completes.

### Declared animations

`struct eqml_program` can list `eqml_track` records: animations that the scene
declares for `x`, `y` or the opacity of a node. A track is a list of keys with a
target value, a duration and a curve, or with a pause. It can repeat for a number
of times or without an end. All tracks start at the first `eqml_ui_tick()`, so
the timeout is zero before it. Each value depends only on the time since then:
a late frame skips motion and does not slow it. The tracks need no storage at run
time. `eqml_ui_create()` refuses two tracks for one property and a track for a
property that an anchor or a press binding controls. After the last finite track
ends, the tracks request no more ticks. A track of a hidden node also requests none,
because nobody sees its motion, except with `reads_places`: then a binding, a
handler or an anchor to a sibling uses a place, as the compiler finds.

### Partial presentation

For a retained framebuffer at a fixed viewport, call `eqml_ui_present()`
with a synchronous presentation callback. The first call covers the whole
scene. Later calls cover the old and new painted bounds, clipped to the scene.
The UI joins bounds that are near each other and calls the callback for each of
at most eight regions, so small nodes far apart do not repaint the area between
them. The bounds include descendant text which can
extend beyond its parent. Changing a string damages the old and new visible
glyph bounds of every text node that shares its slot; transparent or hidden
text contributes no bounds. Layout changes caused by the new text also damage
the old and new bounds of dependent items. A failed layout or text-change
handler invalidates the full scene, and nested text-change handlers request a
full redraw because they may update unrelated state. The UI stores the pending
regions and reuses its existing flat draw list.

The callback can pass the borrowed frame and region to
`eqml_wsdisplay_present_region_at()` with the same viewport offset and
full-width line buffer as a full presentation. The renderer paints the
background and intersecting items in their original order, including items
that overlap a previous position. After a failed callback, its region and the
regions that are not yet painted stay pending for the next call. A successful call with no pending damage skips the
callback. Do not update or destroy the UI from its callback. When replacing
the framebuffer or changing its viewport, paint the full frame at the new
location and restore the old viewport as needed before resuming partial
presentation.

## wsdisplay backend

`eqml_wsdisplay_open()` validates the device's reported geometry, depth,
RGB565 channel masks, stride and framebuffer size before changing the display
to `WSDISPLAYIO_MODE_DUMBFB`. Expected dimensions may be zero to accept the
reported size. `eqml_wsdisplay_present()` renders directly into the mapped
framebuffer one row at a time. `eqml_wsdisplay_present_at()` also accepts a smaller
scene at a caller-selected position and preserves pixels outside that viewport. `eqml_wsdisplay_close()` unmaps, restores the
previous display mode and closes the device. The backend is specific to the
EmberBSD/NetBSD wsdisplay ABI; the portable renderer itself uses no OS APIs.

`eqml_wsdisplay_accelerate()` lets the pixel processor of the display draw, if
the kernel has one (`WSDISPLAYIO_COMPOSE`). It copies the images of the scene to
memory that the hardware reads. Call it after the first presentation, because
these copies take time. On failure the program continues without the hardware.
After success, `eqml_wsdisplay_present_region_at()` prepares a region in a back
picture, and `eqml_wsdisplay_flush()` copies all prepared regions to the screen
together. Call the flush after `eqml_ui_present()`; without the hardware it does
nothing. The scene, the values and the line buffer must stay valid until then.
`eqml_compose_region()` makes the list of draws. The hardware draws images,
rectangles and texts, also translucent ones. The CPU makes a mask of the letters
only when a text changes. A rectangle with round corners is a mask, too: a small
one in full, and a large one only at its upper and lower end. The CPU draws a region into the back picture if it has
an image that is not in the compiled scene, or more than 256 draws. It also does
this for texts and for layers without their own alpha if the kernel is older and
has no `WSCOMPOSE_MASK`. The hardware can round a blended color channel by one step to
the other side. If the hardware fails, the CPU draws the prepared regions again,
and all later ones.

All public operations return 0 on success, -1 on failure and set `errno`.
They do not install signal handlers or own process lifetime; applications
choose their event loop and close the backend during normal shutdown.

## wscons pointer input

`eqml_wsmouse_open()` opens the selected wsmouse unit in nonblocking mode and
negotiates the current wscons event version. Poll the file descriptor, drain
`eqml_wsmouse_read()` until it returns zero, and then process the UI timer.
X and Y reported together produce a single pointer position, including when
the caller's event buffer fills. The adapter translates absolute or relative
motion and the changed button. Event timestamps are in the same monotonic
clock domain as the UI timer. Keyboard modifiers are zero on this input path.

The native regression uses constants from the selected EmberBSD OS checkout:

```sh
"$HOST_PREFIX/bin/python3.15" qml/tests/run-wsmouse.py \
  --host-prefix "$HOST_PREFIX" --wscons-header "$OS_SOURCE/sys/dev/wscons/wsconsio.h" \
  --out "$OUT/test-wsmouse"
```

## Font provenance and licenses

The 8×8 bitmap table is the printable ASCII subset of
[`font8x8_basic`](https://github.com/dhepper/font8x8/blob/master/font8x8_basic.h)
by Daniel Hepper, derived from public-domain IBM VGA bitmap font data by Marcel
Sondaar. The source identifies the font data as Public Domain. Attribution
and the source encoding are retained in [`eqml_font8x8.h`](eqml_font8x8.h).
EmberBSD contributors drew the letters outside ASCII (BSD-2-Clause). Those that
look like a Latin letter have its bitmap.
The renderer and backend are BSD-2-Clause; see the repository [`LICENSE`](../LICENSE).

## Host fixture and target compile

Run the renderer fixture with the selected native Ports compiler:

```sh
make -C qml/tests test \
  CC=/path/to/host-pkg-llvm/bin/clang \
  OUT=/tmp/eqml-test
```

The fixture checks changed pixels for values `21` and `-8`, `INT32_MIN`,
failure propagation, all printable glyphs, ordered mixed Rectangle/Text
painting, parent-relative text centering, rectangle clipping and zero-size
rectangles. It also compares random layers, round corners, clips and random text
with a simple reference painter, and the changed parts of a random list with the
full picture. Compile the EmberBSD backend
with the target compiler and the matching target sysroot, for example:

```sh
clang --target=riscv32--netbsd --sysroot=/path/to/target-sysroot \
  -march=rv32imac -mabi=ilp32 -std=c11 -Wall -Wextra -Werror \
  -Iqml -c qml/eqml_wsdisplay.c -o eqml_wsdisplay.o
```

Host fixtures exercise the portable renderer, not a physical framebuffer.
