/* SPDX-License-Identifier: BSD-2-Clause */
/* Copyright (c) 2026 EmberBSD contributors. */

#ifndef EQML_WSDISPLAY_H
#define EQML_WSDISPLAY_H

#include <stddef.h>
#include <stdint.h>

#include "eqml.h"

struct eqml_surface;

struct eqml_wsdisplay {
	int fd;
	uint8_t *framebuffer;
	size_t map_size;
	size_t stride;
	uint16_t width;
	uint16_t height;
	unsigned int old_mode;
	int mode_changed;
	struct eqml_surface *surface; /* set by eqml_wsdisplay_accelerate() */
};

/* expected_width/height may be zero to accept the device's reported size. */
int eqml_wsdisplay_open(struct eqml_wsdisplay *, const char *device,
	uint16_t expected_width, uint16_t expected_height);

/* Presents all rows with a single caller-owned RGB565 line buffer. */
int eqml_wsdisplay_present(struct eqml_wsdisplay *,
	const struct eqml_scene *, const int32_t *values, uint16_t *line,
	size_t line_pixels);

/* Present inside a rectangular viewport. Pixels outside it are preserved. */
int eqml_wsdisplay_present_at(struct eqml_wsdisplay *, const struct eqml_scene *,
	const int32_t *values, uint16_t x, uint16_t y, uint16_t *line,
	size_t line_pixels);

int eqml_wsdisplay_present_region_at(struct eqml_wsdisplay *, const struct eqml_scene *,
    const int32_t *values, uint16_t x, uint16_t y, const struct eqml_region *,
    uint16_t *line, size_t line_pixels);

/* Let the pixel processor of the display draw, if there is one. The images of
 * the scene are copied to memory that it can read. Return -1 and set errno if
 * this is not possible. The program then continues without it.
 *
 * After success, present_region_at() only prepares a region. Call flush()
 * after the last region of a frame: all regions then appear together. The
 * scene, the values and the line must stay valid until the flush. If the pixel
 * processor fails, the flush draws the regions with the CPU, as all later
 * calls do. The other present functions include the flush. */
int eqml_wsdisplay_accelerate(struct eqml_wsdisplay *,
	const struct eqml_scene *);
int eqml_wsdisplay_flush(struct eqml_wsdisplay *);

/* Restores the previous wsdisplay mode, unmaps and closes. */
int eqml_wsdisplay_close(struct eqml_wsdisplay *);

#endif /* EQML_WSDISPLAY_H */
