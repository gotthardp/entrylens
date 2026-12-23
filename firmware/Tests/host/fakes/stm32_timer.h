// SPDX-License-Identifier: MPL-2.0
/**
 * ST's timer server, for the host tests (fake_board.c): the timers expire in FakeClock_Advance().
 */
#ifndef STM32_TIMER_H
#define STM32_TIMER_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
  UTIL_TIMER_ONESHOT,
  UTIL_TIMER_PERIODIC,
} UTIL_TIMER_Mode_t;

typedef enum
{
  UTIL_TIMER_OK,
} UTIL_TIMER_Status_t;

typedef struct
{
  uint32_t period_ms;
  uint32_t left_ms;
  UTIL_TIMER_Mode_t mode;
  bool running;
  void (*callback)(void *context);
  void *context;
} UTIL_TIMER_Object_t;

UTIL_TIMER_Status_t UTIL_TIMER_Create(UTIL_TIMER_Object_t *timer, uint32_t period_ms,
                                      UTIL_TIMER_Mode_t mode, void (*callback)(void *context),
                                      void *context);
UTIL_TIMER_Status_t UTIL_TIMER_Start(UTIL_TIMER_Object_t *timer);
UTIL_TIMER_Status_t UTIL_TIMER_Stop(UTIL_TIMER_Object_t *timer);
UTIL_TIMER_Status_t UTIL_TIMER_SetPeriod(UTIL_TIMER_Object_t *timer, uint32_t period_ms);

#endif /* STM32_TIMER_H */
