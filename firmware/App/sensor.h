// SPDX-License-Identifier: MPL-2.0
/**
 * VL53L8CX operation (DESIGN.md Sections 4.1, 4.2 and 4.4): loads the image from the NOR while
 * the device joins, ranges continuously in 8x8 mode at 15 Hz, and on errors resets the sensor
 * and retries, every minute for 10 attempts, then hourly. Sets and clears fault bits 0 and 1,
 * and reports the view (view.h).
 */
#ifndef SENSOR_H
#define SENSOR_H

#include <stdbool.h>

/* Called from App_Process() on every pass of the main loop. */
void Sensor_Process(void);

/* Stops ranging and the rest of Sensor_Process() until called with false, which starts ranging
 * again if it ran. For a firmware update (fw_update.h). */
void Sensor_Pause(bool pause);

#endif /* SENSOR_H */
