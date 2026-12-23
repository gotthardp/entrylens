// SPDX-License-Identifier: MPL-2.0
/**
 * Host tests of the firmware image checks (fw_image.c) and the update transfer (fw_receive.c),
 * with the test data of make_fw_test_data.py and the NOR in RAM (fake_nor.c).
 */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "fake_nor.h"
#include "fw_image.h"
#include "fw_receive.h"
#include "monocypher-ed25519.h"
#include "nor_map.h"
#define RTC_BKP_DR3 3U /* the HAL constant reset_reg.h names */
#include "reset_reg.h"
#include "test_check.h"

#define FILE_MAX 16384U

/* test_mailbox.c */
void TestMailbox(const uint8_t *full_patch, uint32_t len, const uint8_t *public_key);

typedef struct
{
  uint8_t data[FILE_MAX];
  size_t len;
} File_t;

static File_t image_a, image_b, full, delta, unsigned_full, other_key;
static uint8_t test_key[FW_PUBLIC_KEY_LEN];

/* The signing key of the firmware build; the host tests pass test_key instead */
const uint8_t fw_signing_key[FW_PUBLIC_KEY_LEN] = { 0 };
const char fw_signing_key_name[] = "none";

static bool Load(const char *name, File_t *file)
{
  char path[128];
  FILE *f;

  snprintf(path, sizeof(path), "Tests/data/%s", name);
  f = fopen(path, "rb");
  if (f == NULL)
  {
    printf("FAIL cannot open %s\n", path);
    failures++;
    return false;
  }
  file->len = fread(file->data, 1U, sizeof(file->data), f);
  fclose(f);
  return true;
}

static bool MemRead(void *context, uint32_t offset, uint8_t *data, size_t len)
{
  const File_t *file = context;

  if ((offset > file->len) || (len > (file->len - offset)))
  {
    return false;
  }
  memcpy(data, &file->data[offset], len);
  return true;
}

static void PutLe32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static uint32_t GetLe32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Sends a Start; returns the answer's status, or -1 without a valid answer. *offset gets the
 * offset to continue at. */
static int Start(uint32_t id, uint32_t size, const char *base, uint32_t *offset)
{
  uint8_t m[1U + 4U + 4U + (2U * FW_VERSION_LEN)] = { FW_MSG_START };
  uint8_t answer[FW_ANSWER_MAX];

  PutLe32(&m[1], id);
  PutLe32(&m[5], size);
  memcpy(&m[9], "1.1.0", 5U);
  if (base != NULL)
  {
    memcpy(&m[9 + FW_VERSION_LEN], base, strlen(base));
  }
  if ((FwReceive_Message(m, sizeof(m), answer) != 6U) || (answer[0] != FW_ANSWER_START))
  {
    return -1;
  }
  *offset = GetLe32(&answer[2]);
  return answer[1];
}

/* Sends patch bytes [from, to) in Data messages of up to FW_DATA_MAX bytes; returns the Result
 * status, -1 if no Result came, or -2 if a message before the last was answered. */
static int Send(const File_t *patch, uint32_t from, uint32_t to)
{
  uint8_t m[FW_MESSAGE_MAX] = { FW_MSG_DATA };
  uint8_t answer[FW_ANSWER_MAX];
  int result = -1;

  while (from < to)
  {
    uint32_t n = ((to - from) < FW_DATA_MAX) ? (to - from) : FW_DATA_MAX;
    size_t len;

    PutLe32(&m[1], from);
    memcpy(&m[5], &patch->data[from], n);
    len = FwReceive_Message(m, 5U + n, answer);
    from += n;
    if (len != 0U)
    {
      if ((from != patch->len) || (len != 2U) || (answer[0] != FW_ANSWER_RESULT))
      {
        return -2;
      }
      result = answer[1];
    }
  }
  return result;
}

/* A whole transfer of patch with base version base (NULL for a full image) */
static int Transfer(uint32_t id, const File_t *patch, const char *base)
{
  uint32_t offset = 1U;

  if ((Start(id, (uint32_t)patch->len, base, &offset) != FW_START_READY) || (offset != 0U))
  {
    return -3;
  }
  return Send(patch, 0U, (uint32_t)patch->len);
}

static bool StagedIs(const File_t *image)
{
  return memcmp(&fake_nor[NOR_FOTA_ADDR], image->data, image->len) == 0;
}

static void TestImage(void)
{
  FwHeader_t header;
  uint8_t zero_key[FW_PUBLIC_KEY_LEN] = { 0 };
  uint8_t raw[FW_HEADER_SIZE];

  CHECK(FwImage_ParseHeader(image_b.data, &header));
  CHECK((header.binary_size + FW_HEADER_SIZE) == image_b.len);
  CHECK(strcmp(header.version, "1.1.0") == 0);
  CHECK(FwImage_CheckHash(&header, MemRead, &image_b));
  CHECK(FwImage_CheckSignature(image_b.data, test_key));
  CHECK(!FwImage_CheckSignature(image_b.data, zero_key));

  /* One bit of the binary, the signed header or the magic changed */
  image_b.data[FW_HEADER_SIZE + 100U] ^= 1U;
  CHECK(!FwImage_CheckHash(&header, MemRead, &image_b));
  image_b.data[FW_HEADER_SIZE + 100U] ^= 1U;
  memcpy(raw, image_b.data, sizeof(raw));
  raw[20] ^= 1U; /* in the version */
  CHECK(!FwImage_CheckSignature(raw, test_key));
  raw[20] ^= 1U;
  raw[0] = 'X';
  CHECK(!FwImage_ParseHeader(raw, &header));
  raw[0] = 'E';
  PutLe32(&raw[8], FW_BINARY_MAX + 1U); /* too large for the slot */
  CHECK(!FwImage_ParseHeader(raw, &header));
}

static void TestTransfer(void)
{
  const FwReceiveConfig_t boot = { NULL, NULL, NULL, test_key };
  const FwReceiveConfig_t app = { "1.0.0", MemRead, &image_a, test_key };
  uint32_t offset;
  uint32_t half = (uint32_t)(full.len / 2U);

  /* The bootloader: a full image */
  FakeNor_Reset();
  FwReceive_Init(&boot);
  CHECK(Transfer(1U, &full, NULL) == FW_RESULT_ACCEPTED);
  CHECK(FwReceive_Accepted() && StagedIs(&image_b));
  CHECK(strcmp(FwReceive_Version(), "1.1.0") == 0);

  /* ... the last Data again (its Result lost) gets the Result again */
  CHECK(Send(&full, (uint32_t)full.len - 100U, (uint32_t)full.len) == FW_RESULT_ACCEPTED);

  /* ... and so does a resume after the link was lost: the Start answers the last Data's offset */
  CHECK((Start(1U, (uint32_t)full.len, NULL, &offset) == FW_START_READY) &&
        (offset > (uint32_t)full.len - FW_DATA_MAX) && (offset < (uint32_t)full.len));
  CHECK(Send(&full, offset, (uint32_t)full.len) == FW_RESULT_ACCEPTED);

  /* ... refuses a patch */
  CHECK(Start(2U, (uint32_t)delta.len, "1.0.0", &offset) == FW_START_WRONG_BASE);

  /* A lost link: the same Start resumes at the first byte not received; repeated and
   * unexpected Data are ignored */
  FakeNor_Reset();
  FwReceive_Init(&boot);
  CHECK((Start(3U, (uint32_t)full.len, NULL, &offset) == FW_START_READY) && (offset == 0U));
  CHECK(Send(&full, 0U, half) == -1);
  CHECK(Send(&full, 0U, FW_DATA_MAX) == -1);         /* again */
  CHECK(Send(&full, half + 1U, half + 10U) == -1); /* ahead */
  CHECK((Start(3U, (uint32_t)full.len, NULL, &offset) == FW_START_READY) && (offset == half));
  CHECK(Send(&full, half, (uint32_t)full.len) == FW_RESULT_ACCEPTED);
  CHECK(FwReceive_Accepted() && StagedIs(&image_b));

  /* A new transfer ID starts again, erasing the staging area */
  CHECK(Start(4U, (uint32_t)full.len, NULL, &offset) == FW_START_READY);
  CHECK(!FwReceive_Accepted() && (fake_nor[NOR_FOTA_ADDR] == 0xFFU));
  CHECK(Send(&full, 0U, (uint32_t)full.len) == FW_RESULT_ACCEPTED);

  /* The firmware: a patch from its own version, or a full image */
  FakeNor_Reset();
  FwReceive_Init(&app);
  CHECK(Transfer(5U, &delta, "1.0.0") == FW_RESULT_ACCEPTED);
  CHECK(FwReceive_Accepted() && StagedIs(&image_b));
  CHECK(Start(6U, (uint32_t)delta.len, "0.9.0", &offset) == FW_START_WRONG_BASE);
  CHECK(Transfer(7U, &full, NULL) == FW_RESULT_ACCEPTED);

  /* Refused images: unsigned, signed with another key, a corrupted patch */
  CHECK(Transfer(8U, &unsigned_full, NULL) == FW_RESULT_BAD_IMAGE);
  CHECK(!FwReceive_Accepted());
  CHECK(Transfer(9U, &other_key, NULL) == FW_RESULT_BAD_IMAGE);
  full.data[full.len / 3U] ^= 0x55U;
  CHECK(Transfer(10U, &full, NULL) > FW_RESULT_ACCEPTED);
  full.data[full.len / 3U] ^= 0x55U;
  CHECK(!FwReceive_Accepted());

  /* A patch of an image that does not fit the slot, or of no bytes */
  CHECK(Start(11U, NOR_FOTA_SIZE + 1U, NULL, &offset) == FW_START_TOO_LARGE);
  CHECK(Start(12U, 0U, NULL, &offset) == FW_START_TOO_LARGE);

  /* A NOR error while erasing */
  FakeNor_FailErase();
  CHECK(Start(13U, (uint32_t)full.len, NULL, &offset) == FW_START_NOR_ERROR);

  /* Messages that are neither Start nor Data */
  {
    uint8_t m[3] = { 0x7FU, 0U, 0U };
    uint8_t answer[FW_ANSWER_MAX];

    CHECK(FwReceive_Message(m, sizeof(m), answer) == 0U);
  }
}

/* The bootloader's counting (reset_reg.h): a run of the firmware is what follows ResetReg_Start */
static void TestResetReg(void)
{
  const uint32_t ten_min = RESET_REG_MAGIC;                 /* written by the firmware at 10 min */
  const uint32_t installed = RESET_REG_MAGIC | RESET_REG_STARTING | RESET_REG_INSTALLED;
  uint32_t reg = 0x12345678U;                               /* after a power-up: anything */

  reg = ResetReg_Start(reg, false);
  CHECK(ResetReg_Count(reg) == 0U);
  CHECK(!ResetReg_Installed(reg));

  /* Fast watchdog resets count up, also when the firmware never ran its own start-up */
  for (uint32_t n = 1U; n <= RESET_FAST_TO_RECOVERY; n++)
  {
    CHECK(ResetReg_FastCount(reg, true) == n);
    reg = ResetReg_Start(reg, true);
    CHECK(ResetReg_Count(reg) == n);
  }

  /* Another reset, or a watchdog reset after 10 min of running, restarts the count */
  CHECK(ResetReg_FastCount(reg, false) == 0U);
  CHECK(ResetReg_FastCount(ten_min, true) == 0U);
  CHECK(ResetReg_Count(ResetReg_Start(ten_min, true)) == 0U);

  /* The install mark: kept over other resets within the 10 min, gone after them */
  CHECK(ResetReg_Installed(installed));
  CHECK(ResetReg_FastCount(installed, true) == 1U);
  CHECK(ResetReg_Installed(ResetReg_Start(installed, false)));
  CHECK(!ResetReg_Installed(ResetReg_Start(ten_min, false)));
  CHECK(!ResetReg_Installed(RESET_REG_INSTALLED | RESET_REG_STARTING)); /* no magic */
}

/* When the bootloader enters recovery instead of starting the firmware */
static void TestRecoveryReason(void)
{
  const uint32_t installed = RESET_REG_MAGIC | RESET_REG_STARTING | RESET_REG_INSTALLED;
  uint32_t reg = ResetReg_Start(0U, false);

  /* The slot holds no valid image */
  CHECK(ResetReg_RecoveryReason(false, reg, false) != NULL);
  CHECK(ResetReg_RecoveryReason(true, reg, false) == NULL);

  /* The third fast watchdog reset in a row; another reset restarts the count */
  for (uint32_t n = 1U; n < RESET_FAST_TO_RECOVERY; n++)
  {
    CHECK(ResetReg_RecoveryReason(true, reg, true) == NULL);
    reg = ResetReg_Start(reg, true);
  }
  CHECK(ResetReg_RecoveryReason(true, reg, true) != NULL);
  CHECK(ResetReg_RecoveryReason(true, reg, false) == NULL);

  /* The first one within 10 min after an install, but no other reset */
  CHECK(ResetReg_RecoveryReason(true, installed, true) != NULL);
  CHECK(ResetReg_RecoveryReason(true, installed, false) == NULL);
  CHECK(ResetReg_RecoveryReason(true, ResetReg_Start(installed, false), true) != NULL);
  CHECK(ResetReg_RecoveryReason(true, RESET_REG_MAGIC, true) == NULL); /* it ran 10 min */
}

void TestFwUpdate(void)
{
  uint8_t seed[32];
  uint8_t secret[64];

  TestResetReg();
  TestRecoveryReason();

  for (uint32_t i = 0U; i < sizeof(seed); i++)
  {
    seed[i] = (uint8_t)i;
  }
  crypto_ed25519_key_pair(secret, test_key, seed); /* the test key of make_fw_test_data.py */
  if (!Load("fw_a.bin", &image_a) || !Load("fw_b.bin", &image_b) ||
      !Load("fw_full.patch", &full) || !Load("fw_delta.patch", &delta) ||
      !Load("fw_unsigned.patch", &unsigned_full) || !Load("fw_other_key.patch", &other_key))
  {
    return;
  }
  TestImage();
  TestTransfer();
  TestMailbox(full.data, (uint32_t)full.len, test_key);
}
