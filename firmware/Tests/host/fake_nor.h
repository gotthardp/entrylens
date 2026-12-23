// SPDX-License-Identifier: MPL-2.0
/**
 * The NOR flash for the host tests (fake_nor.c).
 */
#ifndef FAKE_NOR_H
#define FAKE_NOR_H

#include <stdint.h>

#include "nor_flash.h"

extern uint8_t fake_nor[NOR_SIZE];

/* Erases the whole flash and clears the failure injection */
void FakeNor_Reset(void);

/* The next erase fails */
void FakeNor_FailErase(void);

#endif /* FAKE_NOR_H */
