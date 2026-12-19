/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 EmberBSD contributors.
 *
 * Run one compiled network on the Intel NPU.  README.md is the contract.
 */

#ifndef IVPURT_H_
#define IVPURT_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ivpurt;

/*
 * Open the device and load a network.  Return 0, or an errno value and a
 * message in "err".
 */
int	ivpurt_open(const char *device, const char *blob, struct ivpurt **rtp,
	    char *err, size_t errlen);
void	ivpurt_close(struct ivpurt *);

unsigned ivpurt_inputs(const struct ivpurt *);
unsigned ivpurt_outputs(const struct ivpurt *);

/* A tensor buffer and its size in bytes.  NULL if "i" is out of range. */
void	*ivpurt_input(struct ivpurt *, unsigned i, size_t *size);
const void *ivpurt_output(struct ivpurt *, unsigned i, size_t *size);

/* Run the network once on the current contents of the input buffers. */
int	ivpurt_infer(struct ivpurt *, unsigned timeout_ms);

/* The message of the last failed ivpurt_infer(). */
const char *ivpurt_error(const struct ivpurt *);

#ifdef __cplusplus
}
#endif

#endif /* !IVPURT_H_ */
