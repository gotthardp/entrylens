// SPDX-License-Identifier: MPL-2.0
/**
 * RAK's factory configuration record in the RAK3172's MCU flash (firmware DESIGN.md Section 2.1).
 * Its format is undocumented; this parser follows the record found on the bring-up board
 * (Tests/data/rak_08037000.bin, with made-up IDs).
 */
#ifndef RAK_RECORD_H
#define RAK_RECORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RAK_RECORD_ADDR 0x08037000UL
#define RAK_RECORD_SIZE 0x60U /* bytes the parser needs */

/* Extracts the DevEUI from a copy of the record: the record must start with DD CC BB AA and
 * hold two equal DevEUI copies that are neither all zeros nor all ones. */
bool RakRecord_GetDevEui(const uint8_t *record, size_t len, uint8_t dev_eui[8]);

#endif /* RAK_RECORD_H */
