// SPDX-License-Identifier: MPL-2.0
/**
 * NOR records. Multi-byte header fields are little-endian, as the MCU stores them.
 */
#include "nor_record.h"

#include <string.h>

#include "crc.h"
#include "nor_flash.h"

#define CHUNK_SIZE 256U

typedef struct
{
  char magic[4];
  uint16_t version;
  uint16_t reserved;
  uint32_t payload_len;
  uint32_t crc;
} RecordHeader_t;

_Static_assert(sizeof(RecordHeader_t) == NOR_RECORD_HEADER_SIZE, "NOR record header layout");

/* The CRC covers header bytes 0-11, i.e. everything before the CRC field. */
#define HEADER_CRC_LEN offsetof(RecordHeader_t, crc)

static size_t PayloadLength(const NorRecordPart_t *parts, size_t part_count)
{
  size_t len = 0U;

  for (size_t i = 0U; i < part_count; i++)
  {
    len += parts[i].len;
  }
  return len;
}

/* Builds the header the given payload must have. */
static void BuildHeader(RecordHeader_t *header, const char magic[4],
                        const NorRecordPart_t *parts, size_t part_count)
{
  uint32_t crc;

  memcpy(header->magic, magic, sizeof(header->magic));
  header->version = NOR_RECORD_VERSION;
  header->reserved = 0U;
  header->payload_len = (uint32_t)PayloadLength(parts, part_count);
  crc = Crc32_Update(0U, (const uint8_t *)header, HEADER_CRC_LEN);
  for (size_t i = 0U; i < part_count; i++)
  {
    crc = Crc32_Update(crc, parts[i].data, parts[i].len);
  }
  header->crc = crc;
}

NorRecordStatus_t NorRecord_Check(uint32_t addr, const char magic[4], uint32_t max_len,
                                  uint32_t *payload_len)
{
  RecordHeader_t header;
  uint8_t chunk[CHUNK_SIZE];
  uint32_t crc;

  if (Nor_Read(addr, (uint8_t *)&header, sizeof(header)) != NOR_STATUS_OK)
  {
    return NOR_RECORD_IO_ERROR;
  }
  /* A length beyond the flash is damage as well, not a flash that does not respond */
  if ((memcmp(header.magic, magic, sizeof(header.magic)) != 0) ||
      (header.version != NOR_RECORD_VERSION) || (header.payload_len > max_len) ||
      (header.payload_len > (NOR_SIZE - NOR_RECORD_HEADER_SIZE - addr)))
  {
    return NOR_RECORD_INVALID;
  }

  crc = Crc32_Update(0U, (const uint8_t *)&header, HEADER_CRC_LEN);
  for (uint32_t done = 0U; done < header.payload_len; done += CHUNK_SIZE)
  {
    uint32_t len = header.payload_len - done;

    if (len > CHUNK_SIZE)
    {
      len = CHUNK_SIZE;
    }
    if (Nor_Read(addr + NOR_RECORD_HEADER_SIZE + done, chunk, len) != NOR_STATUS_OK)
    {
      return NOR_RECORD_IO_ERROR;
    }
    crc = Crc32_Update(crc, chunk, len);
  }
  if (crc != header.crc)
  {
    return NOR_RECORD_INVALID;
  }

  if (payload_len != NULL)
  {
    *payload_len = header.payload_len;
  }
  return NOR_RECORD_OK;
}

NorRecordStatus_t NorRecord_Compare(uint32_t addr, const char magic[4],
                                    const NorRecordPart_t *parts, size_t part_count)
{
  RecordHeader_t expected;
  RecordHeader_t actual;
  uint8_t chunk[CHUNK_SIZE];
  uint32_t nor_addr = addr + NOR_RECORD_HEADER_SIZE;

  BuildHeader(&expected, magic, parts, part_count);
  if (Nor_Read(addr, (uint8_t *)&actual, sizeof(actual)) != NOR_STATUS_OK)
  {
    return NOR_RECORD_IO_ERROR;
  }
  if (memcmp(&expected, &actual, sizeof(expected)) != 0)
  {
    /* Tell a valid record with other content from a missing or broken one */
    NorRecordStatus_t status = NorRecord_Check(addr, magic, UINT32_MAX, NULL);

    return (status == NOR_RECORD_OK) ? NOR_RECORD_DIFFERENT : status;
  }

  /* Same header and CRC; compare the payload byte by byte as well */
  for (size_t i = 0U; i < part_count; i++)
  {
    for (size_t done = 0U; done < parts[i].len; done += CHUNK_SIZE)
    {
      size_t len = parts[i].len - done;

      if (len > CHUNK_SIZE)
      {
        len = CHUNK_SIZE;
      }
      if (Nor_Read(nor_addr, chunk, len) != NOR_STATUS_OK)
      {
        return NOR_RECORD_IO_ERROR;
      }
      if (memcmp(chunk, &parts[i].data[done], len) != 0)
      {
        return NOR_RECORD_DIFFERENT;
      }
      nor_addr += len;
    }
  }
  return NOR_RECORD_OK;
}

NorRecordStatus_t NorRecord_Write(uint32_t addr, const char magic[4],
                                  const NorRecordPart_t *parts, size_t part_count)
{
  RecordHeader_t header;
  uint32_t end = addr + NOR_RECORD_HEADER_SIZE + (uint32_t)PayloadLength(parts, part_count);
  uint32_t nor_addr = addr + NOR_RECORD_HEADER_SIZE;

  BuildHeader(&header, magic, parts, part_count);

  for (uint32_t sector = addr & ~(NOR_SECTOR_SIZE - 1U); sector < end; sector += NOR_SECTOR_SIZE)
  {
    if (Nor_EraseSector(sector) != NOR_STATUS_OK)
    {
      return NOR_RECORD_IO_ERROR;
    }
  }
  for (size_t i = 0U; i < part_count; i++)
  {
    if (Nor_Write(nor_addr, parts[i].data, parts[i].len) != NOR_STATUS_OK)
    {
      return NOR_RECORD_IO_ERROR;
    }
    nor_addr += parts[i].len;
  }
  if (Nor_Write(addr, (const uint8_t *)&header, sizeof(header)) != NOR_STATUS_OK)
  {
    return NOR_RECORD_IO_ERROR;
  }

  return NorRecord_Compare(addr, magic, parts, part_count);
}

const char *NorRecord_StatusText(NorRecordStatus_t status)
{
  switch (status)
  {
    case NOR_RECORD_OK:        return "ok";
    case NOR_RECORD_INVALID:   return "invalid";
    case NOR_RECORD_DIFFERENT: return "different";
    default:                   return "NOR not responding";
  }
}
