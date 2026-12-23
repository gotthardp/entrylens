// SPDX-License-Identifier: MPL-2.0
/**
 * Host tests for the NOR records (Board/nor_record.c), on the flash in RAM (fake_nor.c).
 */
#include <string.h>

#include "fake_nor.h"
#include "nor_record.h"
#include "test_check.h"

#define ADDR  0x1000U
#define MAGIC NOR_RECORD_MAGIC_TOF_IMAGE

void TestNorRecord(void)
{
  static uint8_t image[NOR_SECTOR_SIZE + 500U]; /* more than a sector */
  const uint8_t version[4] = { 1U, 2U, 3U, 4U };
  const NorRecordPart_t parts[] = { { version, sizeof(version) }, { image, sizeof(image) } };
  const uint32_t len = sizeof(version) + sizeof(image);
  uint8_t header[NOR_RECORD_HEADER_SIZE];
  uint32_t payload_len = 0U;

  for (size_t i = 0U; i < sizeof(image); i++)
  {
    image[i] = (uint8_t)(i * 7U);
  }
  FakeNor_Reset();
  CHECK(NorRecord_Compare(ADDR, MAGIC, parts, 2U) == NOR_RECORD_INVALID); /* blank */
  CHECK(NorRecord_Write(ADDR, MAGIC, parts, 2U) == NOR_RECORD_OK);
  CHECK(NorRecord_Check(ADDR, MAGIC, len, &payload_len) == NOR_RECORD_OK);
  CHECK(payload_len == len);
  CHECK(NorRecord_Check(ADDR, MAGIC, len - 1U, NULL) == NOR_RECORD_INVALID);
  CHECK(NorRecord_Check(ADDR, NOR_RECORD_MAGIC_CONFIG, len, NULL) == NOR_RECORD_INVALID);

  /* Another payload, then a damaged one, whose header is still the expected one */
  image[300]++;
  CHECK(NorRecord_Compare(ADDR, MAGIC, parts, 2U) == NOR_RECORD_DIFFERENT);
  image[300]--;
  fake_nor[ADDR + 1000U] ^= 1U;
  CHECK(NorRecord_Check(ADDR, MAGIC, len, NULL) == NOR_RECORD_INVALID);
  CHECK(NorRecord_Compare(ADDR, MAGIC, parts, 2U) == NOR_RECORD_DIFFERENT);
  CHECK(NorRecord_Write(ADDR, MAGIC, parts, 2U) == NOR_RECORD_OK); /* written over it */

  /* A damaged length is a broken record, to be written again, not a flash that does not respond:
   * within the flash, beyond its end, and as large as can be */
  memcpy(header, &fake_nor[ADDR], sizeof(header));
  for (size_t byte = 8U; byte < 12U; byte++)
  {
    fake_nor[ADDR + byte] ^= 0x04U;
    CHECK(NorRecord_Compare(ADDR, MAGIC, parts, 2U) == NOR_RECORD_INVALID);
    memcpy(&fake_nor[ADDR], header, sizeof(header));
  }
  memset(&fake_nor[ADDR + 8U], 0xFF, 4U);
  CHECK(NorRecord_Compare(ADDR, MAGIC, parts, 2U) == NOR_RECORD_INVALID);

  /* A flash that does fail */
  FakeNor_FailErase();
  CHECK(NorRecord_Write(ADDR, MAGIC, parts, 2U) == NOR_RECORD_IO_ERROR);
}
