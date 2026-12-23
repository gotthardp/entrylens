// SPDX-License-Identifier: MPL-2.0
/**
 * The firmware update's link to the phone (fw_mailbox.h).
 */
#include "fw_mailbox.h"

#include <stdbool.h>
#include <stddef.h>

#include "board.h"
#include "fw_receive.h"
#include "main.h"

#define RETRY_MS        10U   /* RF busy: I2C tried again after this */
#define ENABLE_RETRY_MS 1000U /* RF busy while enabling the mailbox */

static uint8_t message[NFC_MB_SIZE] FW_RECEIVE_RAM;
static uint16_t message_len; /* a message read and not yet handled, or 0 */
static uint8_t answer[FW_ANSWER_MAX];
static size_t answer_len; /* an answer not yet sent, or 0 */
static bool enabled;
static bool failure_reported;
static NfcStatus_t enable_status;
static volatile bool gpo_pulse;
static bool read_due;
static uint32_t wait_tick; /* no access until wait_ms after this tick */
static uint32_t wait_ms;

static void Wait(uint32_t ms)
{
  wait_tick = HAL_GetTick();
  wait_ms = ms;
}

static FwMailboxEvent_t Enable(void)
{
  enable_status = Nfc_MailboxEnable();
  if (enable_status == NFC_OK)
  {
    enabled = true;
    read_due = true; /* a message may have arrived before */
    return FW_MAILBOX_READY;
  }
  Wait(ENABLE_RETRY_MS);
  if (failure_reported)
  {
    return FW_MAILBOX_NOTHING;
  }
  failure_reported = true;
  return FW_MAILBOX_FAILED;
}

static FwMailboxEvent_t Read(void)
{
  uint8_t ctrl;
  bool arrived;

  if (!Nfc_MailboxControl(&ctrl))
  {
    Wait(RETRY_MS);
    return FW_MAILBOX_NOTHING;
  }
  arrived = ((ctrl & NFC_RF_PUT_MSG) != 0U);
  if (arrived && !Nfc_MailboxRead(message, &message_len))
  {
    message_len = 0U;
    Wait(RETRY_MS);
    return FW_MAILBOX_NOTHING;
  }
  read_due = false;
  return arrived ? FW_MAILBOX_MESSAGE : FW_MAILBOX_NOTHING;
}

static FwMailboxEvent_t SendAnswer(void)
{
  uint8_t ctrl;

  if (!Nfc_MailboxWrite(answer, (uint16_t)answer_len))
  {
    if (Nfc_MailboxControl(&ctrl) && ((ctrl & NFC_RF_PUT_MSG) != 0U))
    {
      /* The phone lost the sensor and has written a new message, so it no longer waits for this
       * answer; the tag refuses the answer until that message is read */
      answer_len = 0U;
      read_due = true;
      return FW_MAILBOX_NOTHING;
    }
    Wait(RETRY_MS);
    return FW_MAILBOX_NOTHING;
  }
  answer_len = 0U;
  return FW_MAILBOX_ANSWERED;
}

void FwMailbox_Init(void)
{
  message_len = 0U;
  answer_len = 0U;
  enabled = false;
  failure_reported = false;
  enable_status = NFC_NO_ANSWER;
  gpo_pulse = false;
  read_due = false;
  wait_ms = 0U;
}

void FwMailbox_OnGpo(void)
{
  gpo_pulse = true;
}

FwMailboxEvent_t FwMailbox_Process(void)
{
  if (Board_ElapsedMs(wait_tick) < wait_ms)
  {
    return FW_MAILBOX_NOTHING;
  }
  wait_ms = 0U;
  if (!enabled)
  {
    return Enable();
  }
  if (message_len != 0U)
  {
    answer_len = FwReceive_Message(message, message_len, answer);
    message_len = 0U;
    return FW_MAILBOX_NOTHING;
  }
  if (answer_len != 0U)
  {
    return SendAnswer();
  }
  /* Cleared only when seen, and before the read: a pulse lost here would lose the phone's message,
   * for which no other pulse comes */
  if (gpo_pulse)
  {
    gpo_pulse = false;
    read_due = true;
  }
  return read_due ? Read() : FW_MAILBOX_NOTHING;
}

const uint8_t *FwMailbox_Answer(void)
{
  return answer;
}

NfcStatus_t FwMailbox_EnableStatus(void)
{
  return enable_status;
}
