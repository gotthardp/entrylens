// SPDX-License-Identifier: MPL-2.0
/**
 * VL53L8CX initialisation with the sensor image streamed from external storage (the NOR).
 */
#ifndef VL53L8CX_NOR_INIT_H
#define VL53L8CX_NOR_INIT_H

#include "vl53l8cx_api.h"

/* Reads len bytes of the sensor image from offset into data; returns 0 on success. */
typedef int (*Vl53l8cxImageRead_t)(uint32_t offset, uint8_t *data, uint16_t len);

/* vl53l8cx_init() with the image upload streamed from read_image. */
uint8_t vl53l8cx_init_streamed(VL53L8CX_Configuration *p_dev, Vl53l8cxImageRead_t read_image);

#endif /* VL53L8CX_NOR_INIT_H */
