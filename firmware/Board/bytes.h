// SPDX-License-Identifier: MPL-2.0
/**
 * Integers in byte buffers: little-endian in the firmware image and the update messages,
 * big-endian in the uplinks.
 */
#ifndef BYTES_H
#define BYTES_H

#include <stdint.h>

static inline uint32_t Bytes_GetLe32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void Bytes_PutLe32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static inline void Bytes_PutBe32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

#endif /* BYTES_H */
