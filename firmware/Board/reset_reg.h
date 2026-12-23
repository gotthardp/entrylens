// SPDX-License-Identifier: MPL-2.0
/**
 * The fast-reset register (DESIGN.md Sections 3.1 and 4.6), shared by the bootloader, which
 * counts fast watchdog resets in it before each start of the operational firmware, decides on NFC
 * recovery and sets the install mark, and the operational firmware, which reads the count and
 * clears the register after 10 min of running. An RTC backup register: it survives resets but not
 * a power-off (VBAT is tied to VDD in the RAK3172).
 *
 * Layout: magic in bits 31-16; STARTING in bit 15 while the current run is younger than 10 min;
 * INSTALLED in bit 14 from an install until the new firmware has run 10 min; the count of fast
 * watchdog resets in a row in bits 7-0. A watchdog reset is fast if STARTING was still set.
 */
#ifndef RESET_REG_H
#define RESET_REG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RESET_REG              RTC_BKP_DR3 /* DR0-DR2 hold the timer server's time */
#define RESET_REG_MAGIC        0xE1A00000UL
#define RESET_REG_MAGIC_MASK   0xFFFF0000UL
#define RESET_REG_STARTING     0x00008000UL
#define RESET_REG_INSTALLED    0x00004000UL
#define RESET_REG_COUNT_MASK   0x000000FFUL

#define RESET_FAST_PERIOD_MS   (10UL * 60UL * 1000UL)
#define RESET_FAST_TO_RECOVERY 3U /* the bootloader enters NFC recovery at this count */

/* The count of fast watchdog resets in a row including this reset, from the register as the
 * previous run left it and whether this reset was a watchdog reset. */
static inline uint32_t ResetReg_FastCount(uint32_t reg, bool watchdog_reset)
{
  bool valid = ((reg & RESET_REG_MAGIC_MASK) == RESET_REG_MAGIC);

  return (watchdog_reset && valid && ((reg & RESET_REG_STARTING) != 0U))
           ? ((reg & RESET_REG_COUNT_MASK) + 1U)
           : 0U;
}

/* True if the previous run was started by an install and has not run 10 min yet */
static inline bool ResetReg_Installed(uint32_t reg)
{
  return ((reg & RESET_REG_MAGIC_MASK) == RESET_REG_MAGIC) &&
         ((reg & RESET_REG_STARTING) != 0U) && ((reg & RESET_REG_INSTALLED) != 0U);
}

/* The register for a start of the operational firmware: STARTING, the count including this
 * reset, and the install mark while the 10 min after an install last */
static inline uint32_t ResetReg_Start(uint32_t reg, bool watchdog_reset)
{
  uint32_t installed = ResetReg_Installed(reg) ? RESET_REG_INSTALLED : 0U;

  return RESET_REG_MAGIC | RESET_REG_STARTING | installed |
         (ResetReg_FastCount(reg, watchdog_reset) & RESET_REG_COUNT_MASK);
}

/* Why the bootloader enters NFC recovery (DESIGN.md Section 3.1); NULL when it starts the
 * firmware */
static inline const char *ResetReg_RecoveryReason(bool slot_valid, uint32_t reg,
                                                  bool watchdog_reset)
{
  uint32_t fast = ResetReg_FastCount(reg, watchdog_reset);

  if (!slot_valid)
  {
    return "no valid firmware";
  }
  if ((fast >= 1U) && ResetReg_Installed(reg))
  {
    return "fast watchdog reset after an install";
  }
  return (fast >= RESET_FAST_TO_RECOVERY) ? "repeated fast watchdog resets" : NULL;
}

/* The count the bootloader wrote for this run */
static inline uint32_t ResetReg_Count(uint32_t reg)
{
  return ((reg & RESET_REG_MAGIC_MASK) == RESET_REG_MAGIC) ? (reg & RESET_REG_COUNT_MASK) : 0U;
}

#endif /* RESET_REG_H */
