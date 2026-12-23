// SPDX-License-Identifier: MPL-2.0
/**
 * Operational firmware image (DESIGN.md Section 4.7.1): a 512-byte header, then the binary, in
 * the application slot and in the NOR staging area alike. Shared by the bootloader, the
 * operational firmware and the host tests.
 */
#ifndef FW_IMAGE_H
#define FW_IMAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FW_SLOT_ADDR       0x0800A000UL           /* application slot in the MCU flash */
#define FW_SLOT_SIZE       (212UL * 1024UL)       /* up to the LoRaWAN context page */
#define FW_HEADER_SIZE     512U
#define FW_VECTOR_ADDR     (FW_SLOT_ADDR + FW_HEADER_SIZE)
#define FW_BINARY_MAX      (FW_SLOT_SIZE - FW_HEADER_SIZE)
#define FW_VERSION_LEN     32U  /* zero-padded */
#define FW_HASH_LEN        64U  /* SHA-512 */
#define FW_SIGNATURE_LEN   64U  /* Ed25519 */
#define FW_SIGNED_LEN      108U /* header bytes 0-107 are signed */
#define FW_PUBLIC_KEY_LEN  32U

typedef struct
{
  uint32_t binary_size;
  char version[FW_VERSION_LEN + 1U];
  uint8_t hash[FW_HASH_LEN];
  uint8_t signature[FW_SIGNATURE_LEN];
} FwHeader_t;

/* Reads len bytes at offset from the image start (the header is at offset 0); false on error */
typedef bool (*FwImage_Read_t)(void *context, uint32_t offset, uint8_t *data, size_t len);

/* Parses a header: magic, format version 1 and a binary size of 1 to FW_BINARY_MAX bytes. */
bool FwImage_ParseHeader(const uint8_t raw[FW_HEADER_SIZE], FwHeader_t *header);

/* True if the SHA-512 of the binary matches the header's hash; reads in chunks through read. */
bool FwImage_CheckHash(const FwHeader_t *header, FwImage_Read_t read, void *context);

/* True if the header's signature over bytes 0-107 is valid for public_key; an unsigned header
 * (zero signature) is not. */
bool FwImage_CheckSignature(const uint8_t raw[FW_HEADER_SIZE],
                            const uint8_t public_key[FW_PUBLIC_KEY_LEN]);

/* The developer's public key the bootloader and the firmware check signatures with (the build
 * takes it from the file named by the CMake option FW_SIGNING_KEY). */
extern const uint8_t fw_signing_key[FW_PUBLIC_KEY_LEN];
extern const char fw_signing_key_name[];

#endif /* FW_IMAGE_H */
