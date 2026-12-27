// SPDX-License-Identifier: MPL-2.0
/**
 * Status LED (DESIGN.md Section 4.5): steady green when joined, steady orange (red and green)
 * while joining, steady red while a fault stops the counting (VL53L8CX or P25Q40SH). With another
 * fault bit set, or the view obstructed, it alternates 2 s in the join colour and 2 s red. Each
 * counted passage turns it off for 0.5 s, with at least 0.2 s lit before the next one, so it keeps
 * up with about 1.4 people a second; a passage blink takes priority over red. During an NFC
 * transfer it blinks fast in the join colour instead. A dark LED therefore means no power or no
 * firmware running.
 */
#include "led.h"

#include <stdint.h>

#include "board.h"
#include "faults.h"
#include "main.h"
#include "stm32_timer.h"
#include "view.h"

#define LED_TICK_MS             100U
#define LED_FAULT_PERIOD_TICKS  40U /* 4 s: 2 s in the join colour, then 2 s red */
#define LED_FAULT_RED_TICKS     20U
#define LED_PASSAGE_OFF_TICKS   5U  /* 0.5 s dark per passage */
#define LED_PASSAGE_GAP_TICKS   2U  /* 0.2 s lit between passage blinks */
#define LED_MAX_PENDING         20U /* passage blinks queued at most (14 s) */
#define LED_NOT_COUNTING        (FAULT_TOF | FAULT_NOR) /* faults that stop the counting */

static UTIL_TIMER_Object_t led_timer;
static bool led_started;
static volatile bool joined;
static volatile uint8_t passage_blinks; /* queued by the main loop, shown by the tick */
static volatile bool transfer;

/* Runs in the RTC alarm interrupt. */
static void OnLedTick(void *context)
{
  static uint8_t tick;      /* position in the fault period */
  static uint8_t off_ticks; /* dark ticks left in the current passage blink */
  static uint8_t gap_ticks; /* lit ticks left before the next passage blink */
  uint8_t faults = Faults_Get();
  bool red = !joined;
  bool green = true;

  (void)context;
  if (((faults & LED_NOT_COUNTING) != 0U) ||
      (((faults != 0U) || View_Obstructed()) &&
       (tick >= (LED_FAULT_PERIOD_TICKS - LED_FAULT_RED_TICKS))))
  {
    red = true;
    green = false;
  }
  if ((off_ticks == 0U) && (gap_ticks == 0U) && (passage_blinks > 0U))
  {
    passage_blinks--;
    off_ticks = LED_PASSAGE_OFF_TICKS;
  }
  if (off_ticks > 0U)
  {
    red = false;
    green = false;
    off_ticks--;
    if (off_ticks == 0U)
    {
      gap_ticks = LED_PASSAGE_GAP_TICKS;
    }
  }
  else if (gap_ticks > 0U)
  {
    gap_ticks--;
  }
  if (transfer)
  {
    bool on = (tick % 2U) == 0U;

    red = on && !joined;
    green = on;
  }
  Board_LedSet(red, green);
  tick = (uint8_t)((tick + 1U) % LED_FAULT_PERIOD_TICKS);
}

void Led_Start(void)
{
  UTIL_TIMER_Create(&led_timer, LED_TICK_MS, UTIL_TIMER_PERIODIC, OnLedTick, NULL);
  UTIL_TIMER_Start(&led_timer);
  led_started = true;
}

void Led_SetJoined(bool is_joined)
{
  joined = is_joined;
}

void Led_SetTransfer(bool is_transfer)
{
  transfer = is_transfer;
}

void Led_FlashPassage(void)
{
  uint32_t primask = __get_PRIMASK();

  __disable_irq(); /* the tick decrements the count in the RTC alarm interrupt */
  if (passage_blinks < LED_MAX_PENDING)
  {
    passage_blinks++;
  }
  __set_PRIMASK(primask);
}

void Led_Stop(void)
{
  if (led_started)
  {
    UTIL_TIMER_Stop(&led_timer);
  }
  Board_LedSet(true, false);
}
