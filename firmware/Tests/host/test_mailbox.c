// SPDX-License-Identifier: MPL-2.0
/**
 * Host tests of the firmware update's link to the phone (Board/fw_mailbox.c), with the real receive
 * code and a fake tag. The phone writes a message as soon as the mailbox is free, so its GPO pulse
 * comes at the worst moment: while the sensor's read of the previous message ends.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "bytes.h"
#include "fake_board.h"
#include "fake_nor.h"
#include "fw_mailbox.h"
#include "fw_receive.h"
#include "test_check.h"

/* The tag and the phone */
static uint8_t box[NFC_MB_SIZE];
static uint16_t box_len;
static bool from_phone;
static bool from_sensor;
static uint32_t busy;    /* this many accesses fail: RF busy */
static uint32_t reads_busy; /* this many reads of a message fail, the look before them not */
static uint32_t accesses;
static NfcStatus_t enable_result;
static const uint8_t *patch;
static uint32_t patch_len;
static uint32_t patch_sent;

static bool Access(void)
{
  accesses++;
  if (busy > 0U)
  {
    busy--;
    return false;
  }
  return true;
}

static void PhoneWrites(const uint8_t *data, uint16_t len)
{
  memcpy(box, data, len);
  box_len = len;
  from_phone = true;
  FwMailbox_OnGpo();
}

static void PhoneSendsData(void)
{
  uint8_t m[FW_MESSAGE_MAX] = { FW_MSG_DATA };
  uint32_t n = patch_len - patch_sent;

  n = (n < FW_DATA_MAX) ? n : FW_DATA_MAX;
  if (n == 0U)
  {
    return;
  }
  Bytes_PutLe32(&m[1], patch_sent);
  memcpy(&m[5], &patch[patch_sent], n);
  patch_sent += n;
  PhoneWrites(m, (uint16_t)(5U + n));
}

static void PhoneStarts(void)
{
  uint8_t m[9U + (2U * FW_VERSION_LEN)] = { FW_MSG_START };

  Bytes_PutLe32(&m[1], 77U);
  Bytes_PutLe32(&m[5], patch_len);
  memcpy(&m[9], "0.0.2", 5U);
  patch_sent = 0U;
  PhoneWrites(m, sizeof(m));
}

NfcStatus_t Nfc_MailboxEnable(void)
{
  accesses++;
  return enable_result;
}

bool Nfc_MailboxControl(uint8_t *ctrl)
{
  *ctrl = (uint8_t)(NFC_MB_EN | (from_phone ? NFC_RF_PUT_MSG : 0U) |
                    (from_sensor ? NFC_HOST_PUT_MSG : 0U));
  return Access();
}

bool Nfc_MailboxRead(uint8_t *data, uint16_t *len)
{
  if (!Access())
  {
    return false;
  }
  if (reads_busy > 0U)
  {
    reads_busy--;
    return false;
  }
  CHECK(from_phone);
  memcpy(data, box, box_len);
  *len = box_len;
  from_phone = false;
  if (data[0] == FW_MSG_DATA)
  {
    PhoneSendsData(); /* before this read returns to the sensor's code */
  }
  return true;
}

bool Nfc_MailboxWrite(const uint8_t *data, uint16_t len)
{
  if (!Access())
  {
    return false;
  }
  if (from_phone)
  {
    return false; /* the tag refuses a message while the phone's is unread */
  }
  memcpy(box, data, len);
  box_len = len;
  from_sensor = true;
  return true;
}

/* Calls the module until it reports event, for 5 s at most; true if it did */
static bool Until(FwMailboxEvent_t event)
{
  for (uint32_t ms = 0U; ms < 5000U; ms++)
  {
    if (FwMailbox_Process() == event)
    {
      return true;
    }
    FakeClock_Advance(1U);
  }
  return false;
}

static void Begin(const FwReceiveConfig_t *config)
{
  FakeNor_Reset();
  FakeClock_Reset();
  from_phone = false;
  from_sensor = false;
  busy = 0U;
  reads_busy = 0U;
  accesses = 0U;
  enable_result = NFC_OK;
  FwReceive_Init(config);
  FwMailbox_Init();
}

static void TestEnable(const FwReceiveConfig_t *config)
{
  Begin(config);
  enable_result = NFC_CONFIG_FAILED;
  CHECK(FwMailbox_Process() == FW_MAILBOX_FAILED);
  CHECK(FwMailbox_EnableStatus() == NFC_CONFIG_FAILED);
  /* Tried again every second, but reported once */
  for (uint32_t ms = 0U; ms < 2500U; ms++)
  {
    FakeClock_Advance(1U);
    CHECK(FwMailbox_Process() == FW_MAILBOX_NOTHING);
  }
  CHECK(accesses == 3U);
  enable_result = NFC_OK;
  CHECK(Until(FW_MAILBOX_READY));

  /* Without a pulse the tag is left alone, after one look for an earlier message */
  accesses = 0U;
  CHECK(!Until(FW_MAILBOX_MESSAGE));
  CHECK(accesses == 1U);
}

/* A whole transfer; every busy_every-th message finds RF busy three times (0: never) */
static void TestWholeTransfer(const FwReceiveConfig_t *config, uint32_t busy_every)
{
  uint32_t messages = 0U;
  uint32_t expected;

  Begin(config);
  CHECK(Until(FW_MAILBOX_READY));
  PhoneStarts();
  CHECK(Until(FW_MAILBOX_MESSAGE));
  busy = (busy_every > 0U) ? 3U : 0U; /* the answer has to wait */
  CHECK(Until(FW_MAILBOX_ANSWERED));
  CHECK(FwMailbox_Answer()[0] == FW_ANSWER_START);
  CHECK(FwMailbox_Answer()[1] == FW_START_READY);

  from_sensor = false; /* the phone has read it */
  PhoneSendsData();
  expected = (patch_len + FW_DATA_MAX - 1U) / FW_DATA_MAX;
  while ((messages < expected) && Until(FW_MAILBOX_MESSAGE))
  {
    messages++;
    if ((busy_every > 0U) && ((messages % busy_every) == 0U))
    {
      busy = 3U;
    }
  }
  CHECK(messages == expected);
  CHECK(Until(FW_MAILBOX_ANSWERED));
  CHECK(FwMailbox_Answer()[0] == FW_ANSWER_RESULT);
  CHECK(FwMailbox_Answer()[1] == FW_RESULT_ACCEPTED);
  CHECK(FwReceive_Accepted());
}

/* A failed access is not repeated before 10 ms, so the phone gets through */
static void TestBusyWait(const FwReceiveConfig_t *config)
{
  Begin(config);
  CHECK(Until(FW_MAILBOX_READY));
  PhoneStarts();
  busy = 1000U;
  accesses = 0U;
  for (uint32_t ms = 0U; ms < 100U; ms++)
  {
    CHECK(FwMailbox_Process() == FW_MAILBOX_NOTHING);
    FakeClock_Advance(1U);
  }
  CHECK(accesses == 10U);
  busy = 0U;
  reads_busy = 2U; /* the message stays in the tag: read again without another pulse */
  CHECK(Until(FW_MAILBOX_MESSAGE));
  CHECK(reads_busy == 0U);
}

/* The phone lost the sensor and writes its Start again before the answer to its last message went
 * out: the tag refuses that answer until the Start is read */
static void TestStartAgain(const FwReceiveConfig_t *config)
{
  /* The offset of the last Data */
  const uint32_t last = ((patch_len - 1U) / FW_DATA_MAX) * FW_DATA_MAX;

  /* While the first Start erases the staging area */
  Begin(config);
  CHECK(Until(FW_MAILBOX_READY));
  PhoneStarts();
  CHECK(Until(FW_MAILBOX_MESSAGE));
  PhoneStarts();
  CHECK(Until(FW_MAILBOX_MESSAGE));
  CHECK(Until(FW_MAILBOX_ANSWERED));
  CHECK(FwMailbox_Answer()[0] == FW_ANSWER_START);
  CHECK(FwMailbox_Answer()[1] == FW_START_READY);
  CHECK(Bytes_GetLe32(&FwMailbox_Answer()[2]) == 0U);
  from_sensor = false;

  /* While the image is checked after the last Data */
  PhoneSendsData();
  while ((patch_sent < patch_len) && Until(FW_MAILBOX_MESSAGE))
  {
  }
  CHECK(patch_sent == patch_len);
  CHECK(Until(FW_MAILBOX_MESSAGE));
  PhoneStarts();
  CHECK(Until(FW_MAILBOX_MESSAGE));
  CHECK(Until(FW_MAILBOX_ANSWERED));
  CHECK(FwMailbox_Answer()[0] == FW_ANSWER_START);
  CHECK(Bytes_GetLe32(&FwMailbox_Answer()[2]) == last);
  from_sensor = false;
  patch_sent = last;
  PhoneSendsData();
  CHECK(Until(FW_MAILBOX_ANSWERED));
  CHECK(FwMailbox_Answer()[0] == FW_ANSWER_RESULT);
  CHECK(FwMailbox_Answer()[1] == FW_RESULT_ACCEPTED);
}

void TestMailbox(const uint8_t *full_patch, uint32_t len, const uint8_t *public_key)
{
  const FwReceiveConfig_t config = { NULL, NULL, NULL, public_key }; /* as the bootloader's */

  patch = full_patch;
  patch_len = len;
  TestEnable(&config);
  TestWholeTransfer(&config, 0U);
  TestWholeTransfer(&config, 7U);
  TestBusyWait(&config);
  TestStartAgain(&config);
}
