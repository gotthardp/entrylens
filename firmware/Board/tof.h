// SPDX-License-Identifier: MPL-2.0
/**
 * VL53L8CX ToF sensor (hardware DESIGN.md Section 4.6), started with the image from the NOR
 * image record. Does not expose the ULD, so its users need no ULD include paths.
 */
#ifndef TOF_H
#define TOF_H

#include <stdbool.h>
#include <stdint.h>

#define TOF_I2C_ADDR         0x29U     /* 7-bit, the sensor's default; tof.c checks it */
#define TOF_ZONES            64U       /* 8x8 */
#define TOF_TARGETS          2U        /* targets per zone, closest first (CMake sets the ULD's
                                          VL53L8CX_NB_TARGET_PER_ZONE to match) */
#define TOF_STATUS_VALID     5U        /* ULD target status: range valid */
#define TOF_STATUS_VALID_BIG 9U        /* range valid, with large pulse */

/* True for a ULD target status with a valid range. */
static inline bool Tof_TargetValid(uint8_t status)
{
  return (status == TOF_STATUS_VALID) || (status == TOF_STATUS_VALID_BIG);
}

/* Image record payload (firmware DESIGN.md Section 2.2): ULD version field (zero-padded), then
 * the image */
#define TOF_VERSION_LEN       16U
#define TOF_IMAGE_SIZE        0x15000UL /* sensor image size in ULD 2.0.0 */
#define TOF_IMAGE_PAYLOAD_LEN (TOF_VERSION_LEN + TOF_IMAGE_SIZE)

typedef enum
{
  TOF_OK,
  TOF_NO_IMAGE,       /* no valid image record in the NOR */
  TOF_WRONG_IMAGE,    /* image record for another ULD version */
  TOF_NOR_ERROR,
  TOF_WRITE_FAILED,   /* image record read-back mismatch */
  TOF_INIT_FAILED,    /* vl53l8cx_init_streamed() failed */
  TOF_RANGING_FAILED, /* configuring or starting ranging failed */
  TOF_NO_INTERRUPT,   /* frame ready, but TOF_INT did not signal it */
  TOF_NO_FRAME,       /* no frame within the timeout */
} TofStatus_t;

typedef struct
{
  uint8_t targets[TOF_ZONES];                  /* targets detected per zone */
  uint8_t status[TOF_ZONES][TOF_TARGETS];      /* ULD target status, closest target first */
  int16_t distance_mm[TOF_ZONES][TOF_TARGETS];
} TofFrame_t;

/* The ULD version, as stored in the image record. */
extern const char Tof_UldVersion[];

/* Checks the image record and starts the sensor with its image. The sensor rails must be on. */
TofStatus_t Tof_Init(void);

/* Starts continuous 8x8 ranging, closest target first, 20 % sharpener. TOF_INT signals each
 * frame; the first after the start is never valid (status 6 in every zone). */
TofStatus_t Tof_StartRanging(uint8_t frequency_hz);
void Tof_StopRanging(void);

/* True once per frame signalled on TOF_INT since the last call. */
bool Tof_FrameReady(void);

/* Number of TOF_INT interrupts since start-up, for diagnostics. */
uint32_t Tof_InterruptCount(void);

/* Reads the frame signalled by Tof_FrameReady(). */
TofStatus_t Tof_GetFrame(TofFrame_t *frame);

/* Ranges an 8x8 frame and waits for it on TOF_INT; timeout_ms applies per frame. Returns the
 * second frame, as the first after the start is never valid. */
TofStatus_t Tof_ReadFrame(TofFrame_t *frame, uint32_t timeout_ms);

const char *Tof_StatusText(TofStatus_t status);

#endif /* TOF_H */
