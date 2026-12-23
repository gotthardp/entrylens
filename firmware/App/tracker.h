// SPDX-License-Identifier: MPL-2.0
/**
 * Person tracking on the VL53L8CX 8x8 frames: background subtraction, segmentation, track
 * matching and passage detection. The algorithm is described in TRACKER.md; read it before
 * changing tracker.c.
 */
#ifndef TRACKER_H
#define TRACKER_H

#include <stdbool.h>
#include <stdint.h>

#include "tof.h"

#define TRACKER_MAX_TRACKS        8U
#define TRACKER_REGION_UNASSIGNED (-1) /* below the height threshold or not reached */
#define TRACKER_REGION_BOUNDARY   (-2) /* between two watershed regions */

typedef enum
{
  TRACKER_INWARD,
  TRACKER_OUTWARD
} TrackerDirection_t;

typedef struct
{
  TrackerDirection_t direction;
  uint16_t height_mm; /* peak height seen by the track */
} TrackerEvent_t;

typedef struct
{
  bool active;
  float cx, cy;    /* position in zone-grid coordinates; cy is along the crossing axis */
  uint8_t lost;    /* consecutive frames without a matching detection */
  float height_mm; /* peak zone height seen by this track */
  bool first_inner, last_inner;
} TrackerTrack_t;

/* Per-frame diagnostics for the development build's JSON lines (TRACKER.md) */
typedef struct
{
  int16_t height_mm[TOF_ZONES]; /* filtered height above background */
  int8_t region[TOF_ZONES];     /* track slot, or TRACKER_REGION_UNASSIGNED / _BOUNDARY */
} TrackerDiag_t;

/* Clears all state, including the background; the next frames rebuild it. */
void Tracker_Init(void);

/* Drops all tracks without passages and the filter history, and restarts the background's
 * re-learning counts, keeping the background; for a restart of ranging after a gap. */
void Tracker_ClearTracks(void);

/* Processes one frame; writes at most max_events passages to events[] and returns their number.
 * diag may be NULL. */
uint32_t Tracker_Process(const TofFrame_t *frame, TrackerEvent_t *events, uint32_t max_events,
                         TrackerDiag_t *diag);

/* Background distance of a zone in mm, or -1 while the zone has none yet. */
int16_t Tracker_BackgroundMm(uint32_t zone);

/* Frames the scene has been still, towards learning closer (TRACKER.md Section 4.1). */
uint32_t Tracker_StillFrames(void);

/* Track slot 0 to TRACKER_MAX_TRACKS - 1; check its active flag. */
const TrackerTrack_t *Tracker_Track(uint32_t slot);

/* Saddle pairs dropped because the list was full, since Tracker_Init(); expected to stay 0. */
uint32_t Tracker_PairOverflows(void);

#endif /* TRACKER_H */
