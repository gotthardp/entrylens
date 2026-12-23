// SPDX-License-Identifier: MPL-2.0
/**
 * Bootloader (DESIGN.md Section 3): installs a staged image, enters NFC recovery when the
 * operational firmware cannot run, and otherwise starts it.
 */
#include <stdbool.h>
#include <string.h>

#include "board.h"
#include "boot_hw.h"
#include "fw_image.h"
#include "fw_mailbox.h"
#include "fw_receive.h"
#include "main.h"
#include "nfc.h"
#include "nfc_tag.h"
#include "nor_flash.h"
#include "nor_map.h"
#include "reset_reg.h"
#include "bl_version.h"

#define WAIT_BLINK_MS     500U  /* red at 1 Hz while waiting */
#define ACTIVE_BLINK_MS   100U  /* red at 5 Hz while receiving or installing */
#define RECEIVING_MS      3000U /* receiving: a message within this time */
#define RECORD_TRIES      3U    /* RF busy while writing a tag record: tried again 100 ms later */
#define RECORD_RETRY_MS   100U

static uint8_t page[FLASH_PAGE_SIZE];
static const FwReceiveConfig_t receive_config = { NULL, NULL, NULL, fw_signing_key };

/* Red blink with the given half period */
static void Blink(uint32_t half_period_ms)
{
  Board_LedSet(((Board_TicksToMs(HAL_GetTick()) / half_period_ms) % 2U) == 0U, false);
}

static bool SlotRead(void *context, uint32_t offset, uint8_t *data, size_t len)
{
  (void)context;
  memcpy(data, (const uint8_t *)(FW_SLOT_ADDR + offset), len);
  return true;
}

static bool StagingRead(void *context, uint32_t offset, uint8_t *data, size_t len)
{
  (void)context;
  return Nor_Read(NOR_FOTA_ADDR + offset, data, len) == NOR_STATUS_OK;
}

/* True if the vector table behind the header points into RAM and the slot: a signed image built
 * for another address would otherwise crash at every start without a watchdog reset to count */
static bool VectorsValid(void)
{
  const uint32_t *vectors = (const uint32_t *)FW_VECTOR_ADDR;

  return (vectors[0] >= SRAM1_BASE) && (vectors[0] <= (SRAM2_BASE + SRAM2_SIZE)) &&
         ((vectors[1] & 1U) != 0U) && (vectors[1] >= FW_VECTOR_ADDR) &&
         (vectors[1] < (FW_SLOT_ADDR + FW_SLOT_SIZE));
}

/* Section 3.1: an image in the slot is valid with its magic, size and hash, and a vector table
 * inside the slot */
static bool SlotValid(FwHeader_t *header)
{
  BootHw_Refresh();
  return FwImage_ParseHeader((const uint8_t *)FW_SLOT_ADDR, header) &&
         FwImage_CheckHash(header, SlotRead, NULL) && VectorsValid();
}

/* ... one in the staging area also needs the signature */
static bool StagedValid(FwHeader_t *header)
{
  static uint8_t raw[FW_HEADER_SIZE];

  BootHw_Refresh();
  return StagingRead(NULL, 0U, raw, sizeof(raw)) && FwImage_ParseHeader(raw, header) &&
         FwImage_CheckHash(header, StagingRead, NULL) &&
         FwImage_CheckSignature(raw, fw_signing_key);
}

static bool ErasePage(uint32_t addr)
{
  FLASH_EraseInitTypeDef erase = {
    .TypeErase = FLASH_TYPEERASE_PAGES,
    .Page = (addr - FLASH_BASE) / FLASH_PAGE_SIZE,
    .NbPages = 1U,
  };
  uint32_t failed_page;

  return HAL_FLASHEx_Erase(&erase, &failed_page) == HAL_OK;
}

/* Erases slot page n and writes it from the staging area */
static bool InstallPage(uint32_t n, uint32_t image_len)
{
  uint32_t offset = n * FLASH_PAGE_SIZE;
  uint32_t len = image_len - offset;
  uint32_t addr = FW_SLOT_ADDR + offset;

  len = (len < FLASH_PAGE_SIZE) ? len : FLASH_PAGE_SIZE;
  memset(page, 0xFF, sizeof(page));
  BootHw_Refresh();
  Blink(ACTIVE_BLINK_MS);
  if (!StagingRead(NULL, offset, page, len) || !ErasePage(addr))
  {
    return false;
  }
  for (uint32_t i = 0U; i < len; i += 8U)
  {
    uint64_t word;

    memcpy(&word, &page[i], sizeof(word));
    if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr + i, word) != HAL_OK)
    {
      return false;
    }
  }
  return true;
}

/* Writes "<prefix> <value>" into the tag's version record (DESIGN.md Section 2.3.2) if it differs;
 * logged when written or failed. A tag without the record (the first boards) gets it from the
 * operational firmware. */
static void WriteRecord(const char *prefix, size_t len, const char *value)
{
  char text[NFC_RECORD_MAX_LEN + 1U];
  bool changed = false;
  NfcStatus_t status = NFC_NO_ANSWER;

  if (!NfcTag_Record(prefix, value, len, text))
  {
    return;
  }
  for (uint32_t i = 0U; (i < RECORD_TRIES) && (status != NFC_OK) && (status != NFC_NO_RECORD); i++)
  {
    if (i > 0U)
    {
      HAL_Delay(RECORD_RETRY_MS);
    }
    status = Nfc_WriteRecord(prefix, text, len, &changed);
  }
  if (changed || (status != NFC_OK))
  {
    BootHw_Log("tag ", prefix, " ", value, ": ",
               (status == NFC_OK) ? "written" : Nfc_StatusText(status), NULL);
  }
}

/* Section 3.3, steps 2 and 3: the first page last, so a power loss leaves the slot invalid and
 * the next start installs again */
static bool Install(const FwHeader_t *staged)
{
  uint32_t image_len = FW_HEADER_SIZE + staged->binary_size;
  uint32_t pages = (image_len + FLASH_PAGE_SIZE - 1U) / FLASH_PAGE_SIZE;
  FwHeader_t installed;
  bool ok;

  BootHw_Log("install ", staged->version, NULL);
  (void)HAL_FLASH_Unlock();
  __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS);
  ok = ErasePage(FW_SLOT_ADDR);
  for (uint32_t n = 1U; ok && (n < pages); n++)
  {
    ok = InstallPage(n, image_len);
  }
  ok = ok && InstallPage(0U, image_len);
  (void)HAL_FLASH_Lock();
  Board_LedSet(false, false);
  if (!ok || !SlotValid(&installed) || (memcmp(installed.hash, staged->hash, FW_HASH_LEN) != 0))
  {
    BootHw_Log("install failed", NULL);
    return false;
  }
  if (Nor_EraseSector(NOR_FOTA_ADDR) != NOR_STATUS_OK)
  {
    BootHw_Log("staging erase failed", NULL); /* installed again at the next start: harmless */
  }
  /* The install mark and the 10-min flag; the reset flags concern the replaced firmware */
  BootHw_ResetRegWrite(RESET_REG_MAGIC | RESET_REG_STARTING | RESET_REG_INSTALLED);
  __HAL_RCC_CLEAR_RESET_FLAGS();
  return true;
}

/* Section 3.1 step 5, for an image SlotValid() accepted. Does not return. */
static void StartFirmware(const FwHeader_t *header)
{
  BootHw_Log("start ", header->version, NULL);
  Board_LedSet(false, false);
  BootHw_Jump(FW_VECTOR_ADDR);
}

/* Logs the answer the phone gets, and installs an accepted image */
static void Answered(const uint8_t *answer)
{
  FwHeader_t staged;

  BootHw_LogNumber((answer[0] == FW_ANSWER_START) ? "transfer start " : "transfer result ",
                   answer[1]);
  if ((answer[0] == FW_ANSWER_RESULT) && FwReceive_Accepted())
  {
    /* The phone reads the Result while the image is installed */
    if (StagedValid(&staged) && Install(&staged))
    {
      StartFirmware(&staged);
    }
    FwReceive_Init(&receive_config); /* the phone may send it again */
  }
}

/* Section 3.2. Does not return: it starts the received firmware. */
static void Recovery(const char *reason)
{
  bool receiving = false;
  uint32_t last_message_tick = 0U;

  BootHw_Log("recovery: ", reason, NULL);
  WriteRecord(NFC_FIRMWARE_PREFIX, NFC_FIRMWARE_LEN, "not running");
  /* The count and the flags restart, as the firmware does not run to clear them */
  BootHw_ResetRegWrite(RESET_REG_MAGIC);
  __HAL_RCC_CLEAR_RESET_FLAGS();
  FwReceive_Init(&receive_config);
  FwMailbox_Init();

  for (;;)
  {
    BootHw_Refresh();
    receiving = receiving && (Board_ElapsedMs(last_message_tick) < RECEIVING_MS);
    Blink(receiving ? ACTIVE_BLINK_MS : WAIT_BLINK_MS);
    switch (FwMailbox_Process())
    {
      case FW_MAILBOX_READY:
        BootHw_Log("waiting for an image over NFC", NULL);
        break;
      case FW_MAILBOX_MESSAGE:
        receiving = true;
        last_message_tick = HAL_GetTick();
        break;
      case FW_MAILBOX_ANSWERED:
        Answered(FwMailbox_Answer());
        break;
      default: /* nothing, or enabling the mailbox failed: it is tried again */
        break;
    }
  }
}

/* Section 3.1 */
int main(void)
{
  FwHeader_t slot;
  FwHeader_t staged;
  bool slot_valid;
  bool watchdog_reset;
  uint32_t reg;
  const char *recovery_reason;

  BootHw_Init(FwMailbox_OnGpo);
  /* Read, not cleared: the firmware reads them too */
  watchdog_reset = (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) != 0U) ||
                   (__HAL_RCC_GET_FLAG(RCC_FLAG_WWDGRST) != 0U);
  reg = BootHw_ResetRegRead();

  BootHw_Log("bootloader ", BL_VERSION, ", key ", fw_signing_key_name, NULL);
  if (!Nfc_MailboxDisable())
  {
    BootHw_Log("mailbox disable failed", NULL); /* RF busy */
  }
  WriteRecord(NFC_BOOTLOADER_PREFIX, NFC_BOOTLOADER_LEN, BL_VERSION);
  if (Nor_Init() != NOR_STATUS_OK)
  {
    BootHw_Log("NOR failed", NULL);
  }

  slot_valid = SlotValid(&slot);
  if (slot_valid)
  {
    BootHw_Log("installed ", slot.version, NULL);
  }
  if (StagedValid(&staged))
  {
    if (!slot_valid || (memcmp(staged.hash, slot.hash, FW_HASH_LEN) != 0))
    {
      /* Not in recovery: there the record stays "not running", as the write would disable the
       * mailbox and so clear the Result the phone reads during the install */
      WriteRecord(NFC_FIRMWARE_PREFIX, NFC_FIRMWARE_LEN, "installing");
      slot_valid = Install(&staged) && SlotValid(&slot);
      if (slot_valid)
      {
        watchdog_reset = false; /* the flags are cleared */
        reg = BootHw_ResetRegRead();
      }
    }
    else if (Nor_EraseSector(NOR_FOTA_ADDR) == NOR_STATUS_OK)
    {
      /* The installed image again: not checked at every start from now on */
      BootHw_Log("staged image already installed", NULL);
    }
  }

  recovery_reason = ResetReg_RecoveryReason(slot_valid, reg, watchdog_reset);
  if (recovery_reason != NULL)
  {
    Recovery(recovery_reason);
  }
  /* Counted here rather than by the firmware, so a firmware that fails before its own start-up
   * code still reaches recovery */
  BootHw_ResetRegWrite(ResetReg_Start(reg, watchdog_reset));
  StartFirmware(&slot);
  return 0;
}
