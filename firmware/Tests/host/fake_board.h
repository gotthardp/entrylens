// SPDX-License-Identifier: MPL-2.0
/**
 * The clock and the timers for the host tests (fake_board.c).
 */
#ifndef FAKE_BOARD_H
#define FAKE_BOARD_H

#include <stdint.h>

/* Lets the time pass; timers that expire call back, as from the RTC interrupt */
void FakeClock_Advance(uint32_t ms);

/* Forgets all timers */
void FakeClock_Reset(void);

#endif /* FAKE_BOARD_H */
