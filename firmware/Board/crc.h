// SPDX-License-Identifier: MPL-2.0
/**
 * Checksums, in software so the host tests can use them too.
 */
#ifndef CRC_H
#define CRC_H

#include <stddef.h>
#include <stdint.h>

/* CRC-32 as in zlib/Ethernet (reflected polynomial 0xEDB88320), so host tools can use Python's
 * zlib.crc32. Continues crc over data; start with crc = 0, like zlib's crc32(). */
uint32_t Crc32_Update(uint32_t crc, const uint8_t *data, size_t len);

/* CRC-16/MODBUS: the TR005 checksum, also used for the setup firmware's DEVEUI and KEY lines. */
uint16_t Crc16Modbus(const uint8_t *data, size_t len);

#endif /* CRC_H */
