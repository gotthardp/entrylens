// SPDX-License-Identifier: MPL-2.0
/**
 * VL53L8CX ToF sensor on I2C2 through the CubeMX bus layer (custom_bus).
 */
#include "tof.h"

#include <string.h>

#include "board.h"
#include "custom_bus.h"
#include "main.h"
#include "nor_flash.h"
#include "nor_map.h"
#include "nor_record.h"
#include "vl53l8cx_api.h"
#include "vl53l8cx_nor_init.h"

#define IMAGE_DATA_ADDR   (NOR_TOF_IMAGE_ADDR + NOR_RECORD_HEADER_SIZE + TOF_VERSION_LEN)

#define SINGLE_FRAME_HZ 10U /* Tof_ReadFrame() */
#define SHARPENER_PERCENT 20U
#define CALIBRATION_S     60U /* the sensor repeats its temperature calibration */

_Static_assert(sizeof(VL53L8CX_API_REVISION) <= TOF_VERSION_LEN, "ULD version field too short");
_Static_assert((VL53L8CX_DEFAULT_I2C_ADDRESS >> 1) == TOF_I2C_ADDR, "VL53L8CX I2C address");
_Static_assert(VL53L8CX_NB_TARGET_PER_ZONE == TOF_TARGETS,
               "set VL53L8CX_NB_TARGET_PER_ZONE in CMake");

const char Tof_UldVersion[TOF_VERSION_LEN] = VL53L8CX_API_REVISION;

static VL53L8CX_Configuration tof_dev;
static VL53L8CX_ResultsData tof_results;
static volatile bool tof_data_ready;
static volatile uint32_t tof_interrupts;

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == TOF_INT_Pin)
  {
    tof_data_ready = true;
    tof_interrupts++;
  }
}

uint32_t Tof_InterruptCount(void)
{
  return tof_interrupts;
}

static int ReadImage(uint32_t offset, uint8_t *data, uint16_t len)
{
  return (Nor_Read(IMAGE_DATA_ADDR + offset, data, len) == NOR_STATUS_OK) ? 0 : -1;
}

static TofStatus_t CheckImageRecord(void)
{
  uint32_t payload_len;
  char version[TOF_VERSION_LEN];

  switch (NorRecord_Check(NOR_TOF_IMAGE_ADDR, NOR_RECORD_MAGIC_TOF_IMAGE, TOF_IMAGE_PAYLOAD_LEN,
                          &payload_len))
  {
    case NOR_RECORD_OK:
      break;
    case NOR_RECORD_IO_ERROR:
      return TOF_NOR_ERROR;
    default:
      return TOF_NO_IMAGE;
  }
  if (Nor_Read(NOR_TOF_IMAGE_ADDR + NOR_RECORD_HEADER_SIZE, (uint8_t *)version,
               sizeof(version)) != NOR_STATUS_OK)
  {
    return TOF_NOR_ERROR;
  }
  if ((payload_len != TOF_IMAGE_PAYLOAD_LEN) ||
      (memcmp(version, Tof_UldVersion, sizeof(version)) != 0))
  {
    return TOF_WRONG_IMAGE;
  }
  return TOF_OK;
}

TofStatus_t Tof_Init(void)
{
  TofStatus_t status = CheckImageRecord();

  if (status != TOF_OK)
  {
    return status;
  }

  memset(&tof_dev, 0, sizeof(tof_dev));
  tof_dev.platform.address = VL53L8CX_DEFAULT_I2C_ADDRESS;
  tof_dev.platform.Write = BSP_I2C2_WriteReg16;
  tof_dev.platform.Read = BSP_I2C2_ReadReg16;
  tof_dev.platform.GetTick = BSP_GetTick;

  return (vl53l8cx_init_streamed(&tof_dev, ReadImage) == VL53L8CX_STATUS_OK) ? TOF_OK
                                                                              : TOF_INIT_FAILED;
}

TofStatus_t Tof_StartRanging(uint8_t frequency_hz)
{
  /* Closest target first: a head in front of the floor; the sharpener reduces the bleed of a
   * near target into neighbouring zones; the sensor calibrates for its temperature at the start,
   * then by itself after every so many frames (TRACKER.md) */
  if ((vl53l8cx_set_resolution(&tof_dev, VL53L8CX_RESOLUTION_8X8) != VL53L8CX_STATUS_OK) ||
      (vl53l8cx_set_ranging_frequency_hz(&tof_dev, frequency_hz) != VL53L8CX_STATUS_OK) ||
      (vl53l8cx_set_target_order(&tof_dev, VL53L8CX_TARGET_ORDER_CLOSEST) != VL53L8CX_STATUS_OK) ||
      (vl53l8cx_set_sharpener_percent(&tof_dev, SHARPENER_PERCENT) != VL53L8CX_STATUS_OK) ||
      (vl53l8cx_set_VHV_repeat_count(&tof_dev, CALIBRATION_S * frequency_hz) !=
       VL53L8CX_STATUS_OK))
  {
    return TOF_RANGING_FAILED;
  }
  tof_data_ready = false;
  return (vl53l8cx_start_ranging(&tof_dev) == VL53L8CX_STATUS_OK) ? TOF_OK : TOF_RANGING_FAILED;
}

void Tof_StopRanging(void)
{
  (void)vl53l8cx_stop_ranging(&tof_dev);
}

bool Tof_FrameReady(void)
{
  if (!tof_data_ready)
  {
    return false;
  }
  tof_data_ready = false;
  return true;
}

TofStatus_t Tof_GetFrame(TofFrame_t *frame)
{
  if (vl53l8cx_get_ranging_data(&tof_dev, &tof_results) != VL53L8CX_STATUS_OK)
  {
    return TOF_NO_FRAME;
  }
  for (uint32_t zone = 0U; zone < TOF_ZONES; zone++)
  {
    frame->targets[zone] = tof_results.nb_target_detected[zone];
    for (uint32_t target = 0U; target < TOF_TARGETS; target++)
    {
      frame->status[zone][target] = tof_results.target_status[zone * TOF_TARGETS + target];
      frame->distance_mm[zone][target] = tof_results.distance_mm[zone * TOF_TARGETS + target];
    }
  }
  return TOF_OK;
}

TofStatus_t Tof_ReadFrame(TofFrame_t *frame, uint32_t timeout_ms)
{
  uint32_t start;
  uint8_t ready = 0U;
  TofStatus_t status = Tof_StartRanging(SINGLE_FRAME_HZ);

  if (status != TOF_OK)
  {
    return status;
  }

  /* The first frame after the start has status 6 (wrap-around not performed) in every zone, so
   * it is read and discarded; the second is returned. */
  for (uint32_t frame_no = 0U; (frame_no < 2U) && (status == TOF_OK); frame_no++)
  {
    start = HAL_GetTick();
    while (!tof_data_ready && (Board_ElapsedMs(start) < timeout_ms))
    {
    }

    if (!Tof_FrameReady())
    {
      /* Tell a missing interrupt from a missing frame */
      (void)vl53l8cx_check_data_ready(&tof_dev, &ready);
      status = (ready != 0U) ? TOF_NO_INTERRUPT : TOF_NO_FRAME;
    }
    else
    {
      status = Tof_GetFrame(frame);
    }
  }

  Tof_StopRanging();
  return status;
}

const char *Tof_StatusText(TofStatus_t status)
{
  switch (status)
  {
    case TOF_OK:             return "ok";
    case TOF_NO_IMAGE:       return "no image record";
    case TOF_WRONG_IMAGE:    return "image record for another ULD";
    case TOF_NOR_ERROR:      return "NOR error";
    case TOF_WRITE_FAILED:   return "image record read-back mismatch";
    case TOF_INIT_FAILED:    return "sensor init failed";
    case TOF_RANGING_FAILED: return "ranging start failed";
    case TOF_NO_INTERRUPT:   return "frame ready but no TOF_INT";
    case TOF_NO_FRAME:       return "no frame";
    default:                 return "unknown";
  }
}
