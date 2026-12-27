// SPDX-License-Identifier: MPL-2.0
/**
 * Fault code reported in each uplink (DESIGN.md Section 4.4): the hardware faults; what disturbs
 * the sensor's view is reported apart (view.h). Bits may be set and cleared from the main loop
 * and from timer callbacks.
 */
#ifndef FAULTS_H
#define FAULTS_H

#include <stdint.h>

#define FAULT_NOR      (1U << 0) /* P25Q40SH not responding, or image record invalid */
#define FAULT_TOF      (1U << 1) /* VL53L8CX not responding or ranging error */
#define FAULT_NFC      (1U << 2) /* ST25DV04KC not responding */
#define FAULT_WATCHDOG (1U << 7) /* the last reset was by the watchdog, for 24 h */

void Faults_Set(uint8_t bits);
void Faults_Clear(uint8_t bits);
uint8_t Faults_Get(void);

#endif /* FAULTS_H */
