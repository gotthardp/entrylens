// SPDX-License-Identifier: MPL-2.0
/**
 * NFC tag contents: TR005 string, NDEF Text record, Type 5 Tag capability container.
 */
#include "nfc_tag.h"

#include <string.h>

#include "crc.h"
#include "hex.h"

/* Type 5 Tag capability container (NFC Forum T5T): magic, version 1.0 with read access always and
 * write access never (the tag is read-only over RF), memory size in 8-byte units, and the flag
 * for Read Multiple Blocks support */
#define CC_MAGIC            0xE1U
#define CC_VERSION_RO       0x43U
#define CC_FEATURE_MBREAD   0x01U
#define CC_SIZE             4U

#define TLV_NDEF            0x03U
#define TLV_TERMINATOR      0xFEU

/* NDEF record header: SR set, TNF 1 (NFC Forum well-known type), type "T"; MB on the first
 * record, ME on the last */
#define NDEF_HEADER_TEXT_SR 0x11U
#define NDEF_MB             0x80U
#define NDEF_ME             0x40U
#define NDEF_SR             0x10U
#define NDEF_IL             0x08U
#define NDEF_TNF_MASK       0x07U
#define NDEF_LANG           "en"
#define NDEF_TEXT_UTF8      0x00U /* status byte: UTF-8; language code length in the low bits */

/* Without snprintf, which would pull newlib's printf and malloc into the operational firmware */
size_t Tr005_Format(const uint8_t dev_eui[8], char *text, size_t size)
{
  static const char head[] = "LW:D0:" TR005_JOIN_EUI ":";
  static const char profile[] = ":" TR005_PROFILE_ID;
  const size_t len = (sizeof(head) - 1U) + 16U + (sizeof(profile) - 1U); /* before ":C" */
  uint16_t crc;
  uint8_t crc_bytes[2];

  if (size < (len + 6U + 1U)) /* ":C", 4 digits, terminator */
  {
    return 0U;
  }
  memcpy(text, head, sizeof(head) - 1U);
  (void)Hex_Format(dev_eui, 8U, &text[sizeof(head) - 1U], HEX_SIZE(8U));
  memcpy(&text[sizeof(head) - 1U + 16U], profile, sizeof(profile));
  crc = Crc16Modbus((const uint8_t *)text, len);
  crc_bytes[0] = (uint8_t)(crc >> 8);
  crc_bytes[1] = (uint8_t)crc;
  text[len] = ':';
  text[len + 1U] = 'C';
  (void)Hex_Format(crc_bytes, 2U, &text[len + 2U], HEX_SIZE(2U));
  return len + 6U;
}

bool NfcTag_Record(const char *prefix, const char *value, size_t len, char *text)
{
  size_t prefix_len = strlen(prefix);
  size_t value_len = (value != NULL) ? strlen(value) : 0U;

  if ((prefix_len + 1U + value_len) > len)
  {
    return false;
  }
  memset(text, ' ', len);
  text[len] = '\0';
  memcpy(text, prefix, prefix_len);
  if (value != NULL)
  {
    memcpy(&text[prefix_len + 1U], value, value_len);
  }
  return true;
}

size_t NfcTag_Build(const char *const texts[], size_t count, uint32_t mem_size, uint8_t *tag,
                    size_t size)
{
  size_t message_len = 0U;
  size_t total;
  size_t i = 0U;

  for (size_t r = 0U; r < count; r++)
  {
    size_t payload_len = 1U + strlen(NDEF_LANG) + strlen(texts[r]);

    if (payload_len > 255U) /* short record */
    {
      return 0U;
    }
    message_len += 4U + payload_len;
  }
  total = CC_SIZE + 2U + message_len + 1U;
  /* One-byte TLV length */
  if ((count == 0U) || (message_len > 254U) || (total > size) || (total > mem_size) ||
      ((mem_size / 8U) > 255U))
  {
    return 0U;
  }

  tag[i++] = CC_MAGIC;
  tag[i++] = CC_VERSION_RO;
  tag[i++] = (uint8_t)(mem_size / 8U);
  tag[i++] = CC_FEATURE_MBREAD;

  tag[i++] = TLV_NDEF;
  tag[i++] = (uint8_t)message_len;
  for (size_t r = 0U; r < count; r++)
  {
    size_t text_len = strlen(texts[r]);

    tag[i++] = (uint8_t)(NDEF_HEADER_TEXT_SR | ((r == 0U) ? NDEF_MB : 0U) |
                         ((r == (count - 1U)) ? NDEF_ME : 0U));
    tag[i++] = 1U; /* type length */
    tag[i++] = (uint8_t)(1U + strlen(NDEF_LANG) + text_len);
    tag[i++] = 'T';
    tag[i++] = (uint8_t)(NDEF_TEXT_UTF8 | strlen(NDEF_LANG));
    memcpy(&tag[i], NDEF_LANG, strlen(NDEF_LANG));
    i += strlen(NDEF_LANG);
    memcpy(&tag[i], texts[r], text_len);
    i += text_len;
  }

  tag[i++] = TLV_TERMINATOR;
  return i;
}

size_t NfcTag_BuildDevice(const uint8_t dev_eui[8], const char *firmware_version,
                          uint32_t mem_size, uint8_t *tag, size_t size)
{
  char tr005[TR005_MAX_LEN];
  char firmware[NFC_FIRMWARE_LEN + 1U];
  char bootloader[NFC_BOOTLOADER_LEN + 1U];
  const char *const texts[] = { tr005, firmware, bootloader };

  if ((Tr005_Format(dev_eui, tr005, sizeof(tr005)) == 0U) ||
      !NfcTag_Record(NFC_FIRMWARE_PREFIX, firmware_version, NFC_FIRMWARE_LEN, firmware) ||
      !NfcTag_Record(NFC_BOOTLOADER_PREFIX, NULL, NFC_BOOTLOADER_LEN, bootloader))
  {
    return 0U;
  }
  return NfcTag_Build(texts, sizeof(texts) / sizeof(texts[0]), mem_size, tag, size);
}

bool NfcTag_FindRecord(const uint8_t *tag, size_t len, const char *prefix, size_t text_len,
                       size_t *offset)
{
  size_t prefix_len = strlen(prefix);
  size_t i = CC_SIZE;
  size_t end;

  if ((len < (CC_SIZE + 2U)) || (tag[0] != CC_MAGIC) || (tag[2] == 0U) ||
      (tag[i] != TLV_NDEF) || (tag[i + 1U] == 0xFFU))
  {
    return false; /* not our layout: 4-byte CC, the NDEF TLV first, one-byte length */
  }
  end = i + 2U + tag[i + 1U];
  i += 2U;
  if (end > len)
  {
    return false;
  }
  while (i < end)
  {
    uint8_t header = tag[i];
    size_t header_len = ((header & NDEF_IL) != 0U) ? 4U : 3U;
    size_t type_len;
    size_t payload_len;
    size_t type;
    size_t payload;

    if (((header & NDEF_SR) == 0U) || ((i + header_len) > end))
    {
      return false;
    }
    type_len = tag[i + 1U];
    payload_len = tag[i + 2U];
    type = i + header_len;
    payload = type + type_len + (((header & NDEF_IL) != 0U) ? tag[i + 3U] : 0U);
    i = payload + payload_len;
    if (i > end)
    {
      return false;
    }
    if (((header & NDEF_TNF_MASK) == 1U) && (type_len == 1U) && (tag[type] == 'T') &&
        (payload_len > 0U))
    {
      size_t text = payload + 1U + (size_t)(tag[payload] & 0x3FU); /* after the language */

      if (((text + text_len) == i) && (text_len > prefix_len) &&
          (memcmp(&tag[text], prefix, prefix_len) == 0) && (tag[text + prefix_len] == ' '))
      {
        *offset = text;
        return true;
      }
    }
    if ((header & NDEF_ME) != 0U)
    {
      break;
    }
  }
  return false;
}
