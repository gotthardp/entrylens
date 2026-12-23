// SPDX-License-Identifier: MPL-2.0
/**
 * Device configuration record in the NOR.
 */
#include "device_config.h"

#include "nor_flash.h"
#include "nor_map.h"

/* The record may grow within its 4 KB sector; newer fields are appended (DESIGN.md 2.2) */
#define CONFIG_MAX_PAYLOAD (NOR_TOF_IMAGE_ADDR - NOR_CONFIG_ADDR - NOR_RECORD_HEADER_SIZE)

_Static_assert(sizeof(DeviceConfig_t) == 25U, "device configuration payload layout");

NorRecordStatus_t DeviceConfig_Read(DeviceConfig_t *config)
{
  uint32_t payload_len;
  NorRecordStatus_t status =
    NorRecord_Check(NOR_CONFIG_ADDR, NOR_RECORD_MAGIC_CONFIG, CONFIG_MAX_PAYLOAD, &payload_len);

  if (status != NOR_RECORD_OK)
  {
    return status;
  }
  if (payload_len < sizeof(*config))
  {
    return NOR_RECORD_INVALID;
  }
  if (Nor_Read(NOR_CONFIG_ADDR + NOR_RECORD_HEADER_SIZE, (uint8_t *)config, sizeof(*config)) !=
      NOR_STATUS_OK)
  {
    return NOR_RECORD_IO_ERROR;
  }
  if ((config->dev_eui_source != DEVICE_CONFIG_SOURCE_RAK) &&
      (config->dev_eui_source != DEVICE_CONFIG_SOURCE_UID64))
  {
    return NOR_RECORD_INVALID;
  }
  return NOR_RECORD_OK;
}

const char *DeviceConfig_SourceText(uint8_t source)
{
  return (source == DEVICE_CONFIG_SOURCE_RAK) ? "RAK" : "UID64";
}

NorRecordStatus_t DeviceConfig_Write(const DeviceConfig_t *config)
{
  const NorRecordPart_t part = { (const uint8_t *)config, sizeof(*config) };

  return NorRecord_Write(NOR_CONFIG_ADDR, NOR_RECORD_MAGIC_CONFIG, &part, 1U);
}
