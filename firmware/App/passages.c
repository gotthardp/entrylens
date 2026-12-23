// SPDX-License-Identifier: MPL-2.0
/**
 * Passage counters (passages.h); used from the main loop only.
 */
#include "passages.h"

static uint32_t inward_count;
static uint32_t outward_count;

void Passages_Get(uint32_t *inward, uint32_t *outward)
{
  *inward = inward_count;
  *outward = outward_count;
}

void Passages_Count(bool inward)
{
  if (inward)
  {
    inward_count++;
  }
  else
  {
    outward_count++;
  }
}

void Passages_Reset(void)
{
  inward_count = 0U;
  outward_count = 0U;
}
