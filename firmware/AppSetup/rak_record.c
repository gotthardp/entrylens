// SPDX-License-Identifier: MPL-2.0
/**
 * RAK factory record parser. Pure function, also compiled for the host tests.
 */
#include "rak_record.h"

#include <string.h>

/* Layout observed on the bring-up board: magic at 0; DevEUI (MSB first) at 49 and again at 65,
 * each followed by RAK's default JoinEUI */
#define RAK_DEVEUI_OFFSET_1 49U
#define RAK_DEVEUI_OFFSET_2 65U

static const uint8_t rak_magic[4] = { 0xDDU, 0xCCU, 0xBBU, 0xAAU };

bool RakRecord_GetDevEui(const uint8_t *record, size_t len, uint8_t dev_eui[8])
{
  const uint8_t *eui1 = &record[RAK_DEVEUI_OFFSET_1];
  const uint8_t *eui2 = &record[RAK_DEVEUI_OFFSET_2];
  bool all_zero = true;
  bool all_one = true;

  if ((len < RAK_RECORD_SIZE) || (memcmp(record, rak_magic, sizeof(rak_magic)) != 0) ||
      (memcmp(eui1, eui2, 8U) != 0))
  {
    return false;
  }
  for (size_t i = 0U; i < 8U; i++)
  {
    all_zero = all_zero && (eui1[i] == 0x00U);
    all_one = all_one && (eui1[i] == 0xFFU);
  }
  if (all_zero || all_one)
  {
    return false;
  }
  memcpy(dev_eui, eui1, 8U);
  return true;
}
