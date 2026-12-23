// SPDX-License-Identifier: MPL-2.0
/**
 * Writing the VL53L8CX image record (tof_image.h).
 */
#include "tof_image.h"

#include "nor_map.h"
#include "nor_record.h"

/* The sensor image, from ST's ULD (vl53l8cx_buffers.h, compiled into vl53l8cx_api.c) */
extern const uint8_t VL53L8CX_FIRMWARE[];

TofStatus_t Tof_WriteImageRecord(bool *written)
{
  const NorRecordPart_t parts[] = {
    { (const uint8_t *)Tof_UldVersion, TOF_VERSION_LEN },
    { VL53L8CX_FIRMWARE, TOF_IMAGE_SIZE },
  };
  const size_t count = sizeof(parts) / sizeof(parts[0]);
  NorRecordStatus_t status =
    NorRecord_Compare(NOR_TOF_IMAGE_ADDR, NOR_RECORD_MAGIC_TOF_IMAGE, parts, count);

  *written = false;
  if ((status == NOR_RECORD_INVALID) || (status == NOR_RECORD_DIFFERENT))
  {
    *written = true;
    status = NorRecord_Write(NOR_TOF_IMAGE_ADDR, NOR_RECORD_MAGIC_TOF_IMAGE, parts, count);
  }
  switch (status)
  {
    case NOR_RECORD_OK:
      return TOF_OK;
    case NOR_RECORD_IO_ERROR:
      return TOF_NOR_ERROR;
    default:
      return TOF_WRITE_FAILED;
  }
}
