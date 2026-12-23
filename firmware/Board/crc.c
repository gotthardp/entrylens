// SPDX-License-Identifier: MPL-2.0
/**
 * Checksums. CRC-32 uses a 16-entry table: small, and fast enough for the 84 KB sensor image.
 */
#include "crc.h"

static const uint32_t crc_nibble_table[16] = {
  0x00000000UL, 0x1DB71064UL, 0x3B6E20C8UL, 0x26D930ACUL,
  0x76DC4190UL, 0x6B6B51F4UL, 0x4DB26158UL, 0x5005713CUL,
  0xEDB88320UL, 0xF00F9344UL, 0xD6D6A3E8UL, 0xCB61B38CUL,
  0x9B64C2B0UL, 0x86D3D2D4UL, 0xA00AE278UL, 0xBDBDF21CUL,
};

uint32_t Crc32_Update(uint32_t crc, const uint8_t *data, size_t len)
{
  crc = ~crc;
  while (len-- > 0U)
  {
    crc ^= *data++;
    crc = (crc >> 4) ^ crc_nibble_table[crc & 0x0FU];
    crc = (crc >> 4) ^ crc_nibble_table[crc & 0x0FU];
  }
  return ~crc;
}

uint16_t Crc16Modbus(const uint8_t *data, size_t len)
{
  uint16_t crc = 0xFFFFU;

  while (len-- > 0U)
  {
    crc ^= *data++;
    for (uint32_t bit = 0U; bit < 8U; bit++)
    {
      crc = ((crc & 1U) != 0U) ? (uint16_t)((crc >> 1) ^ 0xA001U) : (uint16_t)(crc >> 1);
    }
  }
  return crc;
}
