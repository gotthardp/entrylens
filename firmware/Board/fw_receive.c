// SPDX-License-Identifier: MPL-2.0
/**
 * Firmware update transfer (fw_receive.h). The patch is applied as it arrives: detools reads
 * the base image through the configuration and writes the new image sequentially, which a page
 * buffer collects into whole NOR pages.
 */
#include "fw_receive.h"

#include <string.h>

#include "bytes.h"
#include "detools.h"
#include "nor_flash.h"
#include "nor_map.h"

#define START_LEN        (1U + 4U + 4U + FW_VERSION_LEN + FW_VERSION_LEN)
#define DATA_HEADER_LEN  5U
#define PATCH_MAX        NOR_FOTA_SIZE /* a sane bound; the image itself must fit the slot */
#define STAGING_SECTORS  ((FW_SLOT_SIZE + NOR_SECTOR_SIZE - 1U) / NOR_SECTOR_SIZE)

typedef struct
{
  const FwReceiveConfig_t *config;
  bool active;          /* a transfer has started */
  bool done;            /* its last byte has arrived and the result is known */
  uint32_t transfer_id;
  uint32_t patch_size;
  uint32_t received;    /* patch bytes applied so far */
  uint32_t last_offset; /* offset of the Data that ended the transfer */
  FwResult_t result;    /* first failure, or the final result when done */
  bool failed;
  bool nor_error;       /* a NOR write failed (detools only sees a failed write) */
  uint32_t base_offset; /* detools' position in the base image */
  uint32_t written;     /* image bytes produced */
  uint32_t page_used;   /* bytes in page, which goes to the staging area at written - page_used */
  uint8_t page[NOR_PAGE_SIZE];
  struct detools_apply_patch_t patch;
  FwHeader_t header;    /* of the staged image, when accepted */
} Receive_t;

static Receive_t rx FW_RECEIVE_RAM;

static int BaseRead(void *arg, uint8_t *data, size_t size)
{
  (void)arg;
  if (size == 0U)
  {
    return 0;
  }
  if ((rx.config->base_read == NULL) ||
      !rx.config->base_read(rx.config->base_context, rx.base_offset, data, size))
  {
    return -1;
  }
  rx.base_offset += (uint32_t)size;
  return 0;
}

static int BaseSeek(void *arg, int offset)
{
  (void)arg;
  if ((offset < 0) && ((uint32_t)(-offset) > rx.base_offset))
  {
    return -1;
  }
  rx.base_offset = (uint32_t)((int32_t)rx.base_offset + offset);
  return 0;
}

/* Writes the page buffer's used part to the staging area and empties it */
static bool FlushPage(void)
{
  uint32_t used = rx.page_used;

  rx.page_used = 0U;
  return (used == 0U) ||
         (Nor_Write(NOR_FOTA_ADDR + rx.written - used, rx.page, used) == NOR_STATUS_OK);
}

static int ImageWrite(void *arg, const uint8_t *data, size_t size)
{
  (void)arg;
  if (((uint32_t)size > FW_SLOT_SIZE) || (rx.written > (FW_SLOT_SIZE - (uint32_t)size)))
  {
    return -1; /* the image would not fit the slot */
  }
  while (size > 0U)
  {
    size_t n = NOR_PAGE_SIZE - rx.page_used;

    n = (n < size) ? n : size;
    memcpy(&rx.page[rx.page_used], data, n);
    rx.page_used += (uint32_t)n;
    rx.written += (uint32_t)n;
    data += n;
    size -= n;
    if ((rx.page_used == NOR_PAGE_SIZE) && !FlushPage())
    {
      rx.nor_error = true;
      return -1;
    }
  }
  return 0;
}

static bool StagingRead(void *context, uint32_t offset, uint8_t *data, size_t len)
{
  (void)context;
  return Nor_Read(NOR_FOTA_ADDR + offset, data, len) == NOR_STATUS_OK;
}

/* After the last byte: the end of the patch, the last page, then the staged image's checks */
static FwResult_t Finish(void)
{
  uint8_t raw[FW_HEADER_SIZE];

  if (!rx.failed && (detools_apply_patch_finalize(&rx.patch) < 0))
  {
    rx.failed = true;
    rx.result = rx.nor_error ? FW_RESULT_NOR_ERROR : FW_RESULT_INVALID_PATCH;
  }
  if (rx.failed)
  {
    return rx.result;
  }
  if (!FlushPage())
  {
    return FW_RESULT_NOR_ERROR;
  }
  if (!StagingRead(NULL, 0U, raw, sizeof(raw)))
  {
    return FW_RESULT_NOR_ERROR;
  }
  if (!FwImage_ParseHeader(raw, &rx.header) ||
      ((FW_HEADER_SIZE + rx.header.binary_size) != rx.written))
  {
    return FW_RESULT_BAD_IMAGE;
  }
  if (!FwImage_CheckHash(&rx.header, StagingRead, NULL) ||
      !FwImage_CheckSignature(raw, rx.config->public_key))
  {
    return FW_RESULT_BAD_IMAGE;
  }
  return FW_RESULT_ACCEPTED;
}

static size_t AnswerStart(uint8_t answer[FW_ANSWER_MAX], FwStartStatus_t status, uint32_t offset)
{
  answer[0] = FW_ANSWER_START;
  answer[1] = (uint8_t)status;
  Bytes_PutLe32(&answer[2], offset);
  return 6U;
}

static size_t AnswerResult(uint8_t answer[FW_ANSWER_MAX])
{
  answer[0] = FW_ANSWER_RESULT;
  answer[1] = (uint8_t)rx.result;
  return 2U;
}

/* True if base, FW_VERSION_LEN bytes zero-padded, is empty */
static bool EmptyVersion(const uint8_t *base)
{
  return base[0] == 0U;
}

static bool SameVersion(const uint8_t *base, const char *version)
{
  size_t len = strlen(version);

  if ((len == 0U) || (len > FW_VERSION_LEN) || (memcmp(base, version, len) != 0))
  {
    return false;
  }
  for (size_t i = len; i < FW_VERSION_LEN; i++)
  {
    if (base[i] != 0U)
    {
      return false;
    }
  }
  return true;
}

static size_t Start(const uint8_t *m, uint8_t answer[FW_ANSWER_MAX])
{
  uint32_t id = Bytes_GetLe32(&m[1]);
  uint32_t patch_size = Bytes_GetLe32(&m[5]);
  const uint8_t *base = &m[9 + FW_VERSION_LEN];

  if (!EmptyVersion(base) && ((rx.config->version == NULL) || (rx.config->base_read == NULL) ||
                              !SameVersion(base, rx.config->version)))
  {
    return AnswerStart(answer, FW_START_WRONG_BASE, 0U);
  }
  if ((patch_size == 0U) || (patch_size > PATCH_MAX))
  {
    return AnswerStart(answer, FW_START_TOO_LARGE, 0U);
  }
  if (rx.active && (id == rx.transfer_id) && (patch_size == rx.patch_size))
  {
    /* Resumes after a lost link; once all has arrived, at the last Data, whose answer is the
     * Result the phone missed */
    return AnswerStart(answer, FW_START_READY, rx.done ? rx.last_offset : rx.received);
  }

  memset(&rx.patch, 0, sizeof(rx.patch));
  rx.active = false;
  rx.done = false;
  rx.failed = false;
  rx.nor_error = false;
  rx.received = 0U;
  rx.written = 0U;
  rx.page_used = 0U;
  rx.base_offset = 0U;
  for (uint32_t i = 0U; i < STAGING_SECTORS; i++)
  {
    if (Nor_EraseSector(NOR_FOTA_ADDR + (i * NOR_SECTOR_SIZE)) != NOR_STATUS_OK)
    {
      return AnswerStart(answer, FW_START_NOR_ERROR, 0U);
    }
  }
  if (detools_apply_patch_init(&rx.patch, BaseRead, BaseSeek, patch_size, ImageWrite, NULL) < 0)
  {
    rx.failed = true;
    rx.result = FW_RESULT_INVALID_PATCH;
  }
  rx.active = true;
  rx.transfer_id = id;
  rx.patch_size = patch_size;
  return AnswerStart(answer, FW_START_READY, 0U);
}

static size_t Data(const uint8_t *m, size_t len, uint8_t answer[FW_ANSWER_MAX])
{
  uint32_t offset = Bytes_GetLe32(&m[1]);
  size_t n = len - DATA_HEADER_LEN;

  if (!rx.active || (n == 0U))
  {
    return 0U;
  }
  if (rx.done)
  {
    /* The last Data again: its Result was lost */
    return ((offset + n) == rx.patch_size) ? AnswerResult(answer) : 0U;
  }
  if ((offset != rx.received) || (n > (rx.patch_size - rx.received)))
  {
    return 0U; /* a repeated message, or not the one expected */
  }
  if (!rx.failed && (detools_apply_patch_process(&rx.patch, &m[DATA_HEADER_LEN], n) < 0))
  {
    rx.failed = true;
    rx.result = rx.nor_error ? FW_RESULT_NOR_ERROR : FW_RESULT_INVALID_PATCH;
  }
  rx.received += (uint32_t)n;
  if (rx.received < rx.patch_size)
  {
    return 0U;
  }
  rx.result = Finish();
  rx.done = true;
  rx.last_offset = offset;
  return AnswerResult(answer);
}

void FwReceive_Init(const FwReceiveConfig_t *config)
{
  memset(&rx, 0, sizeof(rx));
  rx.config = config;
}

size_t FwReceive_Message(const uint8_t *message, size_t len, uint8_t answer[FW_ANSWER_MAX])
{
  if ((len == START_LEN) && (message[0] == FW_MSG_START))
  {
    return Start(message, answer);
  }
  if ((len > DATA_HEADER_LEN) && (len <= FW_MESSAGE_MAX) && (message[0] == FW_MSG_DATA))
  {
    return Data(message, len, answer);
  }
  return 0U;
}

bool FwReceive_Accepted(void)
{
  return rx.done && (rx.result == FW_RESULT_ACCEPTED);
}

const char *FwReceive_Version(void)
{
  return rx.header.version;
}
