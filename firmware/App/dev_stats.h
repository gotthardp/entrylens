// SPDX-License-Identifier: MPL-2.0
/**
 * Resource usage of development builds (CMake option DEVELOPMENT): every 10 s one JSON stats line
 * for tracker_display.py (TRACKER.md Section 9). Other builds compile empty functions.
 */
#ifndef DEV_STATS_H
#define DEV_STATS_H

#include <stdint.h>

typedef enum
{
  DEV_STATS_READ,  /* reading a frame over I2C */
  DEV_STATS_TRACK, /* the tracker */
  DEV_STATS_LOG,   /* writing the JSON frame line */
  DEV_STATS_WORKS
} DevStatsWork_t;

/* Starts the cycle counter and fills the free RAM below the stack with a pattern, to find the
 * deepest stack use; call once, early in App_Init(). */
void DevStats_Init(void);
/* Cycle counter, for DevStats_Add(). */
uint32_t DevStats_Now(void);
/* Adds the cycles since start, from DevStats_Now(), to work. */
void DevStats_Add(DevStatsWork_t work, uint32_t start);
/* Counts a frame read; writes the stats line once 10 s have passed since the previous one. */
void DevStats_Frame(void);

#endif /* DEV_STATS_H */
