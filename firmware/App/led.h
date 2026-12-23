// SPDX-License-Identifier: MPL-2.0
/**
 * Status LED states (DESIGN.md Section 4.5).
 */
#ifndef LED_H
#define LED_H

#include <stdbool.h>

/* Starts the LED timer; the LED then shows the join state, faults and passages. */
void Led_Start(void);

/* Tells the LED whether the device has joined; called from the main loop. */
void Led_SetJoined(bool joined);

/* Queues one dark blink (0.5 s off) for a counted passage; called from the main loop. */
void Led_FlashPassage(void);

/* NFC transfer: blinking at 5 Hz (0.1 s on, 0.1 s off) in the join colour, green when joined,
 * orange while joining, over every other state. For a firmware update (fw_update.h). */
void Led_SetTransfer(bool transfer);

/* Stopped state: steady red, the LED timer stopped. */
void Led_Stop(void);

#endif /* LED_H */
