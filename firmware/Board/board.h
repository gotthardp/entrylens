// SPDX-License-Identifier: MPL-2.0
/**
 * Board functions shared by the setup and operational firmware.
 */
#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>
#include <stdint.h>

/* HAL_GetTick() counts RTC ticks, 1024 per second, not milliseconds (cubemx/Core/Src/sys_app.c
 * returns TIMER_IF_GetTimerValue()); HAL_Delay() converts. */

/* Milliseconds from ticks, as a difference of two HAL_GetTick() values. */
uint32_t Board_TicksToMs(uint32_t ticks);

/* Milliseconds since since, a HAL_GetTick() value; taken as a tick difference first, so it stays
 * right across the counter's wrap. */
uint32_t Board_ElapsedMs(uint32_t since);

/* Sets the two colours of the status LED. */
void Board_LedSet(bool red, bool green);

/* Switches on the VL53L8CX supplies: +3V3_TOF (AVDD) first, then +1V8. */
void Board_SensorRailsOn(void);

/* Switches off the VL53L8CX supplies in reverse order: +1V8 first, then +3V3_TOF. */
void Board_SensorRailsOff(void);
/* Time for the sensor rails to settle after switching, in ms */
#define BOARD_RAILS_SETTLE_MS 10U
/* Full VL53L8CX reset (hardware DESIGN.md 4.6): both rails off for BOARD_RAILS_SETTLE_MS, then
 * on again. */
void Board_SensorReset(void);

/* Measures +5V through its ADC divider (R8, R9), using the internal reference to determine VDDA.
 * Returns false on an ADC error. vdda_mv may be NULL. */
bool Board_Read5V(uint32_t *v5_mv, uint32_t *vdda_mv);

#endif /* BOARD_H */
