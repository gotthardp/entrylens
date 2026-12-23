// SPDX-License-Identifier: MPL-2.0
/**
 * Watchdog resets. The bootloader counts fast watchdog resets in the fast-reset register
 * (reset_reg.h) before it starts the firmware and leaves the reset flags for the firmware.
 */
#include "reset_guard.h"

#include "faults.h"
#include "main.h"
#include "reset_reg.h"
#include "stm32_timer.h"

#define WATCHDOG_FAULT_MS    (24UL * 60UL * 60UL * 1000UL)

extern RTC_HandleTypeDef hrtc;

static bool watchdog_reset;
static uint32_t fast_count;
static UTIL_TIMER_Object_t fast_timer;
static UTIL_TIMER_Object_t fault_timer;

void ResetGuard_ReadCause(void)
{
  watchdog_reset = (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) != 0U) ||
                   (__HAL_RCC_GET_FLAG(RCC_FLAG_WWDGRST) != 0U);
  /* An NRST reset keeps the flags, so it would look like another watchdog reset */
  __HAL_RCC_CLEAR_RESET_FLAGS();
}

/* Runs in the RTC alarm interrupt: the run is no longer young, the count restarts and an
 * install mark is cleared. */
static void OnFastPeriodEnd(void *context)
{
  (void)context;
  HAL_RTCEx_BKUPWrite(&hrtc, RESET_REG, RESET_REG_MAGIC);
}

/* Runs in the RTC alarm interrupt. */
static void OnWatchdogFaultEnd(void *context)
{
  (void)context;
  Faults_Clear(FAULT_WATCHDOG);
}

void ResetGuard_Start(void)
{
  /* The register stays as the bootloader wrote it for 10 min: a watchdog reset meanwhile is fast,
   * and one right after an install sends the device into NFC recovery */
  fast_count = ResetReg_Count(HAL_RTCEx_BKUPRead(&hrtc, RESET_REG));

  UTIL_TIMER_Create(&fast_timer, RESET_FAST_PERIOD_MS, UTIL_TIMER_ONESHOT, OnFastPeriodEnd, NULL);
  UTIL_TIMER_Start(&fast_timer);
  if (watchdog_reset)
  {
    Faults_Set(FAULT_WATCHDOG);
    UTIL_TIMER_Create(&fault_timer, WATCHDOG_FAULT_MS, UTIL_TIMER_ONESHOT, OnWatchdogFaultEnd,
                      NULL);
    UTIL_TIMER_Start(&fault_timer);
  }
}

bool ResetGuard_WasWatchdog(void)
{
  return watchdog_reset;
}

uint32_t ResetGuard_FastCount(void)
{
  return fast_count;
}
