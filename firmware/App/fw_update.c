// SPDX-License-Identifier: MPL-2.0
/**
 * Firmware update over NFC (fw_update.h).
 *
 * During a transfer ranging is paused, as its frame reads on the shared I2C bus disturb the NFC
 * link, and the NFC check is skipped. LoRa goes on: uplinks during a transfer did not disturb it.
 */
#include "fw_update.h"

#include <stdint.h>
#include <string.h>

#include "board.h"
#include "bytes.h"
#include "fw_image.h"
#include "fw_mailbox.h"
#include "fw_receive.h"
#include "fw_version.h"
#include "led.h"
#include "nfc.h"
#include "nfc_tag.h"
#include "sensor.h"
#include "stm32_adv_trace.h"
#include "stm32wlxx_hal.h"
#include "sys_app.h"

#define RESUME_AFTER_MS   3000U /* quiet time after the last message before ranging resumes */
#define RESTART_AFTER_MS  2000U /* after an accepted image, so the phone can read the Result */
#define RECORD_TRIES      10U   /* RF busy: the firmware record is tried this often */
#define RECORD_RETRY_MS   1000U
#define STATUS_COUNT      4U    /* statuses of each answer (DESIGN.md Section 4.7.2) */

static FwReceiveConfig_t config FW_RECEIVE_RAM;
static FwHeader_t installed FW_RECEIVE_RAM;
static uint8_t tag_dev_eui[8];
static uint8_t record_tries; /* left for the firmware record; 0 once written or given up */
static uint32_t record_tick; /* the last try */
static bool active;       /* a transfer is in progress: ranging paused */
static bool restart_due;
static uint32_t last_message_tick;
static uint32_t accepted_tick;

static const char *const result_text[STATUS_COUNT] = {
  "accepted", "invalid patch", "wrong hash or signature", "NOR error",
};
static const char *const start_text[STATUS_COUNT] = {
  "ready", "wrong base version", "too large", "NOR error",
};

/* The installed image, header included: the base a patch is applied to */
static bool SlotRead(void *context, uint32_t offset, uint8_t *data, size_t len)
{
  uint32_t image_len = FW_HEADER_SIZE + installed.binary_size;

  (void)context;
  if ((offset > image_len) || (len > (image_len - offset)))
  {
    return false;
  }
  memcpy(data, (const uint8_t *)(FW_SLOT_ADDR + offset), len);
  return true;
}

static void BeginTransfer(void)
{
  last_message_tick = HAL_GetTick();
  if (!active)
  {
    active = true;
    Sensor_Pause(true);
    Led_SetTransfer(true);
  }
}

/* Ranging resumes after a quiet time; a transfer lost midway resumes when the phone returns */
static void EndTransfer(void)
{
  if (active && !restart_due && (Board_ElapsedMs(last_message_tick) >= RESUME_AFTER_MS))
  {
    active = false;
    Sensor_Pause(false);
    Led_SetTransfer(false);
  }
}

/* Logs the answer that went out; after an accepted image the restart follows */
static void Answered(const uint8_t *answer)
{
  if ((answer[0] == FW_ANSWER_START) && (answer[1] < STATUS_COUNT))
  {
    APP_LOG(TS_ON, VLEVEL_M, "NFC update: start, %s\r\n", start_text[answer[1]]);
  }
  else if ((answer[0] == FW_ANSWER_RESULT) && (answer[1] < STATUS_COUNT))
  {
    APP_LOG(TS_ON, VLEVEL_M, "NFC update: %s%s%s\r\n", result_text[answer[1]],
            FwReceive_Accepted() ? ", restarting to install " : "",
            FwReceive_Accepted() ? FwReceive_Version() : "");
    if (FwReceive_Accepted())
    {
      restart_due = true;
      accepted_tick = HAL_GetTick();
    }
  }
}

#ifdef APP_INJECT_UPDATE_FROM_FLASH
/* Test of everything after the NFC link: a patch programmed over SWD at INJECT_PATCH_ADDR (its
 * size, 4 bytes little-endian, then the patch) goes through the receive code as the phone's
 * messages would, from the installed version. */
#define INJECT_PATCH_ADDR 0x08032000UL
#define INJECT_PATCH_MAX  0x5000UL /* below RAK's record at 0x08037000 */

static void InjectUpdate(void)
{
  uint32_t size = *(const uint32_t *)INJECT_PATCH_ADDR;
  const uint8_t *patch = (const uint8_t *)(INJECT_PATCH_ADDR + 4U);
  static uint8_t message[FW_MESSAGE_MAX] FW_RECEIVE_RAM;
  uint8_t answer[FW_ANSWER_MAX];
  size_t len;

  if ((size == 0U) || (size > INJECT_PATCH_MAX) || (config.version == NULL))
  {
    APP_LOG(TS_ON, VLEVEL_M, "NFC update: no injected patch\r\n");
    return;
  }
  memset(message, 0, FW_MESSAGE_MAX);
  message[0] = FW_MSG_START;
  Bytes_PutLe32(&message[1], 1U);
  Bytes_PutLe32(&message[5], size);
  memcpy(&message[9 + FW_VERSION_LEN], config.version, strlen(config.version));
  len = FwReceive_Message(message, 9U + (2U * FW_VERSION_LEN), answer);
  /* The trace's printf has no %lu */
  APP_LOG(TS_ON, VLEVEL_M, "NFC update: injected patch of %u B, start %s\r\n", (unsigned)size,
          ((len == 6U) && (answer[1] < STATUS_COUNT)) ? start_text[answer[1]] : "?");
  len = 0U;
  for (uint32_t offset = 0U; (offset < size) && (len == 0U); offset += FW_DATA_MAX)
  {
    uint32_t n = ((size - offset) < FW_DATA_MAX) ? (size - offset) : FW_DATA_MAX;

    message[0] = FW_MSG_DATA;
    Bytes_PutLe32(&message[1], offset);
    memcpy(&message[5], &patch[offset], n);
    len = FwReceive_Message(message, 5U + n, answer);
  }
  if (len == 2U)
  {
    Answered(answer); /* logged, and the restart scheduled, as for the phone's transfer */
  }
}
#endif

/* The firmware record (DESIGN.md Section 2.3.2). A tag without the version records (the first
 * boards) gets the whole NDEF message, the bootloader record blank until the next start. */
static NfcStatus_t WriteFirmwareRecord(bool *changed)
{
  char firmware[NFC_RECORD_MAX_LEN + 1U];
  uint8_t tag[NFC_TAG_MAX_LEN];
  size_t len;
  NfcStatus_t status;

  /* The build keeps FW_VERSION within 32 characters, so it fits */
  (void)NfcTag_Record(NFC_FIRMWARE_PREFIX, FW_VERSION, NFC_FIRMWARE_LEN, firmware);
  status = Nfc_WriteRecord(NFC_FIRMWARE_PREFIX, firmware, NFC_FIRMWARE_LEN, changed);
  if (status != NFC_NO_RECORD)
  {
    return status;
  }
  len = NfcTag_BuildDevice(tag_dev_eui, FW_VERSION, Nfc_MemSize(), tag, sizeof(tag));
  return (len > 0U) ? Nfc_WriteTag(tag, len, changed) : NFC_WRITE_FAILED;
}

/* The record first, as the tag refuses memory writes once the mailbox is enabled. True once it is
 * written or given up. */
static bool FirmwareRecordDone(void)
{
  bool changed = false;
  NfcStatus_t status;

  if (record_tries == 0U)
  {
    return true;
  }
  if ((record_tries < RECORD_TRIES) && (Board_ElapsedMs(record_tick) < RECORD_RETRY_MS))
  {
    return false;
  }
  record_tick = HAL_GetTick();
  status = WriteFirmwareRecord(&changed);
  record_tries = (status == NFC_OK) ? 0U : (uint8_t)(record_tries - 1U);
  if (record_tries == 0U)
  {
    APP_LOG(TS_ON, VLEVEL_M, "NFC tag: firmware record %s\r\n",
            (status != NFC_OK) ? Nfc_StatusText(status) : (changed ? "written" : "kept"));
  }
  return record_tries == 0U;
}

void FwUpdate_Init(const uint8_t dev_eui[8])
{
  memcpy(tag_dev_eui, dev_eui, sizeof(tag_dev_eui));
  config.version = NULL;
  config.base_read = NULL;
  config.base_context = NULL;
  config.public_key = fw_signing_key;
  if (FwImage_ParseHeader((const uint8_t *)FW_SLOT_ADDR, &installed))
  {
    config.version = installed.version;
    config.base_read = SlotRead;
  }
  FwReceive_Init(&config);

  if (!Nfc_MailboxDisable())
  {
    APP_LOG(TS_ON, VLEVEL_M, "NFC mailbox: disable failed\r\n");
  }
  FwMailbox_Init();
  Nfc_OnGpo(FwMailbox_OnGpo);
  record_tries = RECORD_TRIES;
#ifdef APP_INJECT_UPDATE_FROM_FLASH
  InjectUpdate();
#endif
}

void FwUpdate_Process(void)
{
  if (!FirmwareRecordDone())
  {
    return;
  }
  switch (FwMailbox_Process())
  {
    case FW_MAILBOX_READY:
      APP_LOG(TS_ON, VLEVEL_M, "NFC mailbox: ready for updates\r\n");
      break;
    case FW_MAILBOX_FAILED:
      APP_LOG(TS_ON, VLEVEL_M, "NFC mailbox: %s\r\n", Nfc_StatusText(FwMailbox_EnableStatus()));
      break;
    case FW_MAILBOX_MESSAGE:
      BeginTransfer();
      break;
    case FW_MAILBOX_ANSWERED:
      Answered(FwMailbox_Answer());
      break;
    default:
      break;
  }
  if (restart_due && (Board_ElapsedMs(accepted_tick) >= RESTART_AFTER_MS))
  {
    while (UTIL_ADV_TRACE_IsBufferEmpty() == 0U)
    {
    }
    NVIC_SystemReset(); /* the bootloader installs the staged image */
  }
  EndTransfer();
}

bool FwUpdate_Active(void)
{
  return active;
}
