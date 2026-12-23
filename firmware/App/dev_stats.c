// SPDX-License-Identifier: MPL-2.0
/**
 * Resource usage of development builds (dev_stats.h). Times come from the DWT cycle counter,
 * which wraps after 89 s at 48 MHz, so a 10 s window always fits.
 */
#include "dev_stats.h"

#ifdef APP_DEVELOPMENT

#include <stdbool.h>

#include "board.h"
#include "frame_log.h"
#include "main.h"
#include "tof.h"
#include "tracker.h"
#include "uplink.h"

#define WINDOW_MS      10000U
#define STACK_PATTERN  0xDEADBEEFUL
#define PAINT_MARGIN   64U /* bytes left unpainted below the current stack pointer */

extern uint32_t _end;    /* end of .bss: the lowest address the stack can reach (linker) */
extern uint32_t _estack; /* top of the stack (linker) */

static uint32_t window_tick;
static uint32_t window_cycles;
static uint32_t window_interrupts;
static uint32_t frames;
static uint32_t sum[DEV_STATS_WORKS];
static uint32_t max[DEV_STATS_WORKS];
static uint32_t count[DEV_STATS_WORKS];

void DevStats_Init(void)
{
  volatile uint32_t *p = &_end;
  uint32_t *limit = (uint32_t *)(__get_MSP() - PAINT_MARGIN);
  uint32_t primask = __get_PRIMASK();

  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0U;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  /* Interrupts use the stack below the current stack pointer, so they must not run meanwhile */
  __disable_irq();
  while (p < limit)
  {
    *p++ = STACK_PATTERN;
  }
  __set_PRIMASK(primask);

  window_tick = HAL_GetTick();
  window_cycles = DWT->CYCCNT;
}

uint32_t DevStats_Now(void)
{
  return DWT->CYCCNT;
}

void DevStats_Add(DevStatsWork_t work, uint32_t start)
{
  uint32_t cycles = DWT->CYCCNT - start;

  sum[work] += cycles;
  count[work]++;
  if (cycles > max[work])
  {
    max[work] = cycles;
  }
}

/* Lowest address the stack has written to since DevStats_Init() */
static const uint32_t *StackLow(void)
{
  const volatile uint32_t *p = &_end;

  while ((p < &_estack) && (*p == STACK_PATTERN))
  {
    p++;
  }
  return (const uint32_t *)p;
}

void DevStats_Frame(void)
{
  uint32_t cycles_per_us = SystemCoreClock / 1000000U;
  uint32_t interrupts;
  uint32_t elapsed;
  uint32_t work = 0U;
  const uint32_t *low;
  FrameLogStats_t s;

  frames++;
  if (Board_ElapsedMs(window_tick) < WINDOW_MS)
  {
    return;
  }
  elapsed = DWT->CYCCNT - window_cycles;
  interrupts = Tof_InterruptCount();
  low = StackLow();

  s.frames = frames;
  s.interrupts = interrupts - window_interrupts;
  for (uint32_t w = 0U; w < DEV_STATS_WORKS; w++)
  {
    s.avg_us[w] = (count[w] > 0U) ? (sum[w] / count[w]) / cycles_per_us : 0U;
    s.max_us[w] = max[w] / cycles_per_us;
    work += sum[w];
  }
  /* Per mille, without overflow: elapsed is about 480 million cycles */
  s.work_permille = work / ((elapsed / 1000U) + 1U);
  s.stack_bytes = (uint32_t)((const uint8_t *)&_estack - (const uint8_t *)low);
  s.stack_free_bytes = (uint32_t)((const uint8_t *)low - (const uint8_t *)&_end);
  s.pair_overflows = Tracker_PairOverflows();
  if (!Board_Read5V(&s.v5_mv, &s.vdda_mv))
  {
    s.v5_mv = 0U;
    s.vdda_mv = 0U;
  }
  s.network = Uplink_Status();
  FrameLog_Stats(&s);

  window_tick = HAL_GetTick();
  window_cycles = DWT->CYCCNT;
  window_interrupts = interrupts;
  frames = 0U;
  for (uint32_t w = 0U; w < DEV_STATS_WORKS; w++)
  {
    sum[w] = 0U;
    max[w] = 0U;
    count[w] = 0U;
  }
}

#else

void DevStats_Init(void)
{
}

uint32_t DevStats_Now(void)
{
  return 0U;
}

void DevStats_Add(DevStatsWork_t work, uint32_t start)
{
  (void)work;
  (void)start;
}

void DevStats_Frame(void)
{
}

#endif /* APP_DEVELOPMENT */
