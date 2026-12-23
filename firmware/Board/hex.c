// SPDX-License-Identifier: MPL-2.0
/**
 * Hex text (hex.h).
 */
#include "hex.h"

const char *Hex_Format(const uint8_t *data, size_t len, char *text, size_t size)
{
  static const char digits[] = "0123456789ABCDEF";
  size_t i;

  if (size == 0U)
  {
    return text;
  }
  for (i = 0U; (i < len) && ((2U * i + 2U) < size); i++)
  {
    text[2U * i] = digits[data[i] >> 4];
    text[2U * i + 1U] = digits[data[i] & 0x0FU];
  }
  text[2U * i] = '\0';
  return text;
}
