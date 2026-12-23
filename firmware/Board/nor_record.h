// SPDX-License-Identifier: MPL-2.0
/**
 * NOR records (firmware DESIGN.md Section 2.2): a 16-byte header, then the payload. The header
 * is written last, so an interrupted write leaves no valid record.
 */
#ifndef NOR_RECORD_H
#define NOR_RECORD_H

#include <stddef.h>
#include <stdint.h>

#define NOR_RECORD_HEADER_SIZE 16U
#define NOR_RECORD_VERSION     1U

#define NOR_RECORD_MAGIC_CONFIG    "ELCF"
#define NOR_RECORD_MAGIC_TOF_IMAGE "ELTF"

typedef enum
{
  NOR_RECORD_OK,
  NOR_RECORD_INVALID,  /* no record, wrong magic, version or length, or CRC mismatch */
  NOR_RECORD_DIFFERENT, /* valid, but not the expected content */
  NOR_RECORD_IO_ERROR, /* the NOR did not respond */
} NorRecordStatus_t;

/* One piece of a payload; a payload may consist of several pieces in MCU memory. */
typedef struct
{
  const uint8_t *data;
  size_t len;
} NorRecordPart_t;

const char *NorRecord_StatusText(NorRecordStatus_t status);

/* Checks the record at addr: magic, version, payload length at most max_len, and CRC.
 * On NOR_RECORD_OK, *payload_len (if not NULL) holds the payload length. */
NorRecordStatus_t NorRecord_Check(uint32_t addr, const char magic[4], uint32_t max_len,
                                  uint32_t *payload_len);

/* Checks that the record at addr is valid and holds exactly the given payload. */
NorRecordStatus_t NorRecord_Compare(uint32_t addr, const char magic[4],
                                    const NorRecordPart_t *parts, size_t part_count);

/* Erases the sectors the record needs, writes the payload, then the header, and verifies.
 * Returns NOR_RECORD_OK only if the read-back matches. */
NorRecordStatus_t NorRecord_Write(uint32_t addr, const char magic[4],
                                  const NorRecordPart_t *parts, size_t part_count);

#endif /* NOR_RECORD_H */
