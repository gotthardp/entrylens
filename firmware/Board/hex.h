// SPDX-License-Identifier: MPL-2.0
/**
 * Hex text for EUIs and keys in logs and the NFC record. A pure function, also compiled for the
 * host tests.
 */
#ifndef HEX_H
#define HEX_H

#include <stddef.h>
#include <stdint.h>

/* Text size for len bytes, terminator included */
#define HEX_SIZE(len) (2U * (len) + 1U)

/* Formats data as upper-case hex digits, most significant byte first, and returns text. Writes
 * only whole bytes that fit into size, then the terminator. */
const char *Hex_Format(const uint8_t *data, size_t len, char *text, size_t size);

#endif /* HEX_H */
