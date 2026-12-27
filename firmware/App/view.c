// SPDX-License-Identifier: MPL-2.0
/**
 * The view of the VL53L8CX, as reported in each uplink.
 */
#include "view.h"

#include <string.h>

#include "tof.h"

static volatile bool obstructed; /* also read by the LED tick, in the RTC alarm interrupt */
static bool skip_frame = true;   /* the first after a start of ranging has no valid reading */
static uint32_t frames;          /* of the unfinished 10 s */
static uint8_t missing[TOF_ZONES]; /* of these, the frames without a reading of each zone */
static uint8_t blind;            /* blind zones in the last full 10 s */
static uint8_t worst;            /* the highest since the last uplink sent */
static uint8_t worst_after;      /* the highest since the last View_Report() */

void View_Restart(void)
{
  skip_frame = true;
  frames = 0U;
  memset(missing, 0, sizeof(missing));
}

void View_Frame(uint64_t no_reading)
{
  uint8_t zones = 0U;

  if (skip_frame)
  {
    skip_frame = false;
    return;
  }
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    missing[z] += (uint8_t)((no_reading >> z) & 1U);
  }
  if (++frames < VIEW_FRAMES)
  {
    return;
  }
  for (uint32_t z = 0U; z < TOF_ZONES; z++)
  {
    zones += (missing[z] > VIEW_BLIND_FRAMES) ? 1U : 0U;
  }
  blind = (zones < VIEW_BLIND_MAX) ? zones : (uint8_t)VIEW_BLIND_MAX;
  worst = (blind > worst) ? blind : worst;
  worst_after = (blind > worst_after) ? blind : worst_after;
  frames = 0U;
  memset(missing, 0, sizeof(missing));
}

uint8_t View_Blind(void)
{
  return blind;
}

void View_SetObstructed(bool is_obstructed)
{
  obstructed = is_obstructed;
}

bool View_Obstructed(void)
{
  return obstructed;
}

uint8_t View_Report(void)
{
  worst_after = 0U;
  return (uint8_t)((obstructed ? VIEW_OBSTRUCTED : 0U) | worst);
}

void View_Sent(void)
{
  worst = worst_after;
}
