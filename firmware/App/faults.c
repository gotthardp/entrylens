// SPDX-License-Identifier: MPL-2.0
/**
 * Fault code reported in each uplink.
 */
#include "faults.h"

#include "utilities_conf.h"

static volatile uint8_t faults;

void Faults_Set(uint8_t bits)
{
  UTILS_ENTER_CRITICAL_SECTION();
  faults |= bits;
  UTILS_EXIT_CRITICAL_SECTION();
}

void Faults_Clear(uint8_t bits)
{
  UTILS_ENTER_CRITICAL_SECTION();
  faults &= (uint8_t)~bits;
  UTILS_EXIT_CRITICAL_SECTION();
}

uint8_t Faults_Get(void)
{
  return faults;
}
