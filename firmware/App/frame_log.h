// SPDX-License-Identifier: MPL-2.0
/**
 * Development builds (CMake option DEVELOPMENT, DESIGN.md Section 4.6) write the tracker's view
 * of each frame as one JSON object per line, for tracker_display.py; TRACKER.md describes the
 * fields. A gap in n shows a dropped line. Other builds write nothing.
 */
#ifndef FRAME_LOG_H
#define FRAME_LOG_H

#include <stdint.h>

#include "dev_stats.h"
#include "tracker.h"
#include "uplink.h"

/* Contents of the stats line (dev_stats.h); times per frame */
typedef struct
{
  uint32_t frames;                     /* frames read in the window */
  uint32_t interrupts;                 /* TOF_INT interrupts in the window */
  uint32_t avg_us[DEV_STATS_WORKS];
  uint32_t max_us[DEV_STATS_WORKS];
  uint32_t work_permille;              /* share of the CPU time in the three works */
  uint32_t stack_bytes;                /* deepest stack use since start-up */
  uint32_t stack_free_bytes;           /* RAM below it never reached */
  uint32_t pair_overflows;             /* Tracker_PairOverflows() */
  uint32_t v5_mv;                      /* +5V input, 0 on an ADC error */
  uint32_t vdda_mv;                    /* VDDA (+3V3), 0 on an ADC error */
  UplinkStatus_t network;
} FrameLogStats_t;

/* Restarts the frame numbering, when ranging starts. */
void FrameLog_Start(void);

void FrameLog_Frame(const TrackerDiag_t *diag);
/* Writes the stats line; adds the JSON lines dropped since start-up. */
void FrameLog_Stats(const FrameLogStats_t *stats);

#endif /* FRAME_LOG_H */
