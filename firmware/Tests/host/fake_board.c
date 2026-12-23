// SPDX-License-Identifier: MPL-2.0
/**
 * The clock, the timers and the supply voltage for the host tests. A tick is a millisecond here.
 */
#include <stdio.h>
#include <stdlib.h>

#include "board.h"
#include "fake_board.h"
#include "main.h"
#include "stm32_timer.h"

#define TIMERS_MAX 8U

static uint32_t now_ms = UINT32_MAX - 5000U; /* the counter wraps early in the tests */
static UTIL_TIMER_Object_t *timers[TIMERS_MAX];
static uint32_t timer_count;

void FakeClock_Reset(void)
{
  timer_count = 0U;
}

void FakeClock_Advance(uint32_t ms)
{
  for (; ms > 0U; ms--)
  {
    now_ms++;
    for (uint32_t i = 0U; i < timer_count; i++)
    {
      UTIL_TIMER_Object_t *timer = timers[i];

      if (!timer->running || (--timer->left_ms > 0U))
      {
        continue;
      }
      timer->running = (timer->mode == UTIL_TIMER_PERIODIC);
      timer->left_ms = timer->period_ms;
      timer->callback(timer->context);
    }
  }
}

uint32_t HAL_GetTick(void)
{
  return now_ms;
}

void Error_Handler(void)
{
  printf("FAIL Error_Handler() called\n");
  exit(1);
}

uint32_t Board_TicksToMs(uint32_t ticks)
{
  return ticks;
}

uint32_t Board_ElapsedMs(uint32_t since)
{
  return now_ms - since;
}

bool Board_Read5V(uint32_t *v5_mv, uint32_t *vdda_mv)
{
  *v5_mv = 5012U;
  *vdda_mv = 3300U;
  return true;
}

UTIL_TIMER_Status_t UTIL_TIMER_Create(UTIL_TIMER_Object_t *timer, uint32_t period_ms,
                                      UTIL_TIMER_Mode_t mode, void (*callback)(void *context),
                                      void *context)
{
  if (timer_count == TIMERS_MAX)
  {
    Error_Handler();
  }
  timers[timer_count++] = timer;
  timer->period_ms = period_ms;
  timer->mode = mode;
  timer->running = false;
  timer->callback = callback;
  timer->context = context;
  return UTIL_TIMER_OK;
}

UTIL_TIMER_Status_t UTIL_TIMER_Start(UTIL_TIMER_Object_t *timer)
{
  timer->left_ms = timer->period_ms;
  timer->running = true;
  return UTIL_TIMER_OK;
}

UTIL_TIMER_Status_t UTIL_TIMER_Stop(UTIL_TIMER_Object_t *timer)
{
  timer->running = false;
  return UTIL_TIMER_OK;
}

UTIL_TIMER_Status_t UTIL_TIMER_SetPeriod(UTIL_TIMER_Object_t *timer, uint32_t period_ms)
{
  timer->period_ms = period_ms;
  return UTIL_TIMER_OK;
}
