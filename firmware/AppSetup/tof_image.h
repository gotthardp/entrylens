// SPDX-License-Identifier: MPL-2.0
/**
 * Writing the VL53L8CX image record (DESIGN.md Section 2.2), setup firmware only: it pulls in
 * the 84 KB sensor image.
 */
#ifndef TOF_IMAGE_H
#define TOF_IMAGE_H

#include <stdbool.h>

#include "tof.h"

/* Writes the image record from the image in MCU flash, unless the NOR already holds exactly this
 * record; *written tells whether it wrote. */
TofStatus_t Tof_WriteImageRecord(bool *written);

#endif /* TOF_IMAGE_H */
