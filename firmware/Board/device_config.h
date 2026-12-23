// SPDX-License-Identifier: MPL-2.0
/**
 * Device configuration record in the NOR (firmware DESIGN.md Section 2.2): DevEUI, AppKey and
 * where the DevEUI came from. Shared by the setup and operational firmware.
 */
#ifndef DEVICE_CONFIG_H
#define DEVICE_CONFIG_H

#include <stdint.h>

#include "nor_record.h"

#define DEVICE_CONFIG_SOURCE_RAK   1U /* RAK's factory record: the DevEUI on the module label */
#define DEVICE_CONFIG_SOURCE_UID64 2U /* the MCU's UID64 */

/* Record payload, 25 bytes; EUIs and keys most significant byte first, as printed */
typedef struct
{
  uint8_t dev_eui[8];
  uint8_t app_key[16];
  uint8_t dev_eui_source;
} DeviceConfig_t;

/* Reads and checks the record; NOR_RECORD_OK only for a valid record with a known source.
 * A longer payload is accepted; only its first 25 bytes are read. */
NorRecordStatus_t DeviceConfig_Read(DeviceConfig_t *config);

/* "RAK" or "UID64", as in the logs. */
const char *DeviceConfig_SourceText(uint8_t source);

/* Writes the record and verifies it. */
NorRecordStatus_t DeviceConfig_Write(const DeviceConfig_t *config);

#endif /* DEVICE_CONFIG_H */
