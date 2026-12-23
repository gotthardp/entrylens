// SPDX-License-Identifier: MPL-2.0
/**
 * Contents of the NFC tag (firmware DESIGN.md Section 2.3): an NFC Forum Type 5 Tag with an NDEF
 * message of three Text records: the LoRa Alliance TR005 device identification string, then the
 * firmware and bootloader versions, each padded to a fixed length so it can be rewritten in place.
 * Pure functions, also compiled for the host tests.
 */
#ifndef NFC_TAG_H
#define NFC_TAG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TR005_JOIN_EUI   "0000000000000000"
#define TR005_PROFILE_ID "FFFF0001" /* VendorID FFFF (no LoRa Alliance vendor ID), profile 0001 */
#define TR005_MAX_LEN    64U

#define NFC_TAG_MAX_LEN 192U /* capability container, NDEF TLV with three records, terminator */

/* The version records (Section 2.3.2): "<prefix> <value>", padded with spaces */
#define NFC_FIRMWARE_PREFIX   "Firmware"
#define NFC_FIRMWARE_LEN      41U
#define NFC_BOOTLOADER_PREFIX "Bootloader"
#define NFC_BOOTLOADER_LEN    43U
#define NFC_RECORD_MAX_LEN    43U

/* Formats "LW:D0:<JoinEUI>:<DevEUI>:<ProfileID>:C<Checksum>"; returns its length, 0 on error. */
size_t Tr005_Format(const uint8_t dev_eui[8], char *text, size_t size);

/* Formats a version record of len characters into text (len + 1 bytes): prefix, a space and value,
 * padded with spaces; value NULL gives the prefix and spaces only. False if it does not fit. */
bool NfcTag_Record(const char *prefix, const char *value, size_t len, char *text);

/* Builds the tag memory for user memory of mem_size bytes: capability container (read-only),
 * NDEF TLV with one Text record ("en") per text, terminator TLV. Returns the length, 0 on error. */
size_t NfcTag_Build(const char *const texts[], size_t count, uint32_t mem_size, uint8_t *tag,
                    size_t size);

/* The tag memory of a device: its TR005 record, then the version records, the firmware's with
 * firmware_version (NULL: blank) and the bootloader's blank. Returns the length, 0 on error. */
size_t NfcTag_BuildDevice(const uint8_t dev_eui[8], const char *firmware_version,
                          uint32_t mem_size, uint8_t *tag, size_t size);

/* Finds, in the tag memory read into tag (len bytes), the Text record of exactly text_len
 * characters starting with prefix and a space; *offset gets its text's position. False if the tag
 * has no such record, as before the version records were added. */
bool NfcTag_FindRecord(const uint8_t *tag, size_t len, const char *prefix, size_t text_len,
                       size_t *offset);

#endif /* NFC_TAG_H */
