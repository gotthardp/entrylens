// SPDX-License-Identifier: MPL-2.0
/**
 * Operational firmware image checks (fw_image.h), with Monocypher's SHA-512 and Ed25519.
 */
#include "fw_image.h"

#include <string.h>

#include "bytes.h"
#include "monocypher-ed25519.h"

#define FW_MAGIC          "ELFW"
#define FW_FORMAT_VERSION 1U
#define HASH_CHUNK        256U

bool FwImage_ParseHeader(const uint8_t raw[FW_HEADER_SIZE], FwHeader_t *header)
{
  uint16_t format = (uint16_t)(raw[4] | ((uint16_t)raw[5] << 8));

  if ((memcmp(raw, FW_MAGIC, 4U) != 0) || (format != FW_FORMAT_VERSION))
  {
    return false;
  }
  header->binary_size = Bytes_GetLe32(&raw[8]);
  if ((header->binary_size == 0U) || (header->binary_size > FW_BINARY_MAX))
  {
    return false;
  }
  memcpy(header->version, &raw[12], FW_VERSION_LEN);
  header->version[FW_VERSION_LEN] = '\0';
  memcpy(header->hash, &raw[44], FW_HASH_LEN);
  memcpy(header->signature, &raw[108], FW_SIGNATURE_LEN);
  return true;
}

bool FwImage_CheckHash(const FwHeader_t *header, FwImage_Read_t read, void *context)
{
  crypto_sha512_ctx ctx;
  uint8_t chunk[HASH_CHUNK];
  uint8_t hash[FW_HASH_LEN];
  uint32_t done = 0U;

  crypto_sha512_init(&ctx);
  while (done < header->binary_size)
  {
    size_t len = header->binary_size - done;

    len = (len < sizeof(chunk)) ? len : sizeof(chunk);
    if (!read(context, FW_HEADER_SIZE + done, chunk, len))
    {
      return false;
    }
    crypto_sha512_update(&ctx, chunk, len);
    done += len;
  }
  crypto_sha512_final(&ctx, hash);
  return memcmp(hash, header->hash, sizeof(hash)) == 0;
}

bool FwImage_CheckSignature(const uint8_t raw[FW_HEADER_SIZE],
                            const uint8_t public_key[FW_PUBLIC_KEY_LEN])
{
  return crypto_ed25519_check(&raw[FW_SIGNED_LEN], public_key, raw, FW_SIGNED_LEN) == 0;
}
