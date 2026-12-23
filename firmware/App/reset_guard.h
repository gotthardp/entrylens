// SPDX-License-Identifier: MPL-2.0
/**
 * Watchdog resets (DESIGN.md Sections 4.4 and 4.6): fault bit 7 for 24 h after a watchdog
 * reset, and the count of fast watchdog resets in a row in the fast-reset register (reset_reg.h),
 * at which the bootloader enters NFC recovery instead of starting the firmware.
 */
#ifndef RESET_GUARD_H
#define RESET_GUARD_H

#include <stdbool.h>
#include <stdint.h>

/* Reads and then clears the reset flags; call before anything else reads them. */
void ResetGuard_ReadCause(void);

/* Reads the bootloader's fast-reset count and starts the timers that clear it after 10 min and
 * the watchdog fault after 24 h; needs the RTC (timer server). */
void ResetGuard_Start(void);

/* For the log */
bool ResetGuard_WasWatchdog(void);
uint32_t ResetGuard_FastCount(void);

#endif /* RESET_GUARD_H */
