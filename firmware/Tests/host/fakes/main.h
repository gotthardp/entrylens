// SPDX-License-Identifier: MPL-2.0
/**
 * What the tested modules use of the HAL, for the host tests (fake_board.c).
 */
#ifndef MAIN_H
#define MAIN_H

#include <stdint.h>

uint32_t HAL_GetTick(void);
void Error_Handler(void);

#endif /* MAIN_H */
