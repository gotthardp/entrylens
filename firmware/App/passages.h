// SPDX-License-Identifier: MPL-2.0
/**
 * Passage counters since start-up or rejoin (DESIGN.md Sections 4.2 and 4.3), counted by the
 * tracker (TRACKER.md). 32-bit, wrapping.
 */
#ifndef PASSAGES_H
#define PASSAGES_H

#include <stdbool.h>
#include <stdint.h>

void Passages_Get(uint32_t *inward, uint32_t *outward);

void Passages_Count(bool inward);

/* Restarts both counters at zero, when a rejoin starts. */
void Passages_Reset(void);

#endif /* PASSAGES_H */
