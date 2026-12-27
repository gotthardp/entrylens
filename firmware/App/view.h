// SPDX-License-Identifier: MPL-2.0
/**
 * The view of the VL53L8CX, as reported in each uplink (DESIGN.md Section 4.4): whether it is
 * obstructed, and how many zones are blind. What disturbs the view comes from the surroundings,
 * unlike the hardware faults of faults.h.
 */
#ifndef VIEW_H
#define VIEW_H

#include <stdbool.h>
#include <stdint.h>

#define VIEW_OBSTRUCTED (1U << 7) /* not clear for 5 min */
#define VIEW_BLIND_MAX  63U       /* the largest number in bits 0 to 5: 63 zones or all 64 */
#define VIEW_FRAMES     150U      /* the blind zones are counted over so many: 10 s */
#define VIEW_BLIND_FRAMES (VIEW_FRAMES / 3U) /* a zone is blind if it had no reading in more */

/* Drops the unfinished 10 s; for each start of ranging. */
void View_Restart(void);

/* Adds a frame, with bit z set for each zone z without a valid reading. */
void View_Frame(uint64_t no_reading);

/* Number of blind zones in the last full 10 s, up to VIEW_BLIND_MAX. */
uint8_t View_Blind(void);

void View_SetObstructed(bool is_obstructed);
bool View_Obstructed(void);

/* The byte for an uplink: the flag, and the highest View_Blind() since the last uplink sent.
 * View_Sent() follows when that uplink was sent; without it, the next one reports it again. */
uint8_t View_Report(void);
void View_Sent(void);

#endif /* VIEW_H */
