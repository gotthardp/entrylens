// SPDX-License-Identifier: MPL-2.0
/**
 * Setup firmware steps (DESIGN.md Section 2.1).
 */
#ifndef SETUP_STEPS_H
#define SETUP_STEPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "device_config.h"

/* Fixture target distance for step 9 in mm (cmake -DAPPSETUP_TARGET_MM=...); 0 = not configured,
 * the distance is then not checked and the station refuses the build. */
#ifndef APPSETUP_TARGET_MM
#define APPSETUP_TARGET_MM 0
#endif

/* Runs one step. Returns true on pass and may write a short detail text for the log. */
typedef bool (*StepFunc_t)(char *details, size_t size);

typedef struct
{
  uint8_t number;      /* step number, as in DESIGN.md; below 16 */
  uint16_t needs;      /* bit n set: step n must have passed, otherwise this step is skipped */
  uint32_t timeout_ms; /* a step that takes longer fails */
  StepFunc_t run;
} SetupStep_t;

extern const SetupStep_t setup_steps[];
extern const size_t setup_step_count;

/* The device identity step 6 provided, or NULL if step 6 did not pass. */
const DeviceConfig_t *SetupSteps_Identity(void);

#endif /* SETUP_STEPS_H */
