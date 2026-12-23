// SPDX-License-Identifier: MPL-2.0
/**
 * The firmware update's link to the phone (DESIGN.md Section 4.7.2): takes the phone's messages
 * from the tag's mailbox, passes them to the receive code (fw_receive.h) and puts the answers back.
 * Used by the bootloader's NFC recovery and by the operational firmware.
 *
 * The tag's I2C side is touched only after a GPO pulse: while I2C talks to the tag, the phone's
 * commands get error 0Fh and an Inventory gets no answer, and Android's presence check is such an
 * Inventory, so it would drop the tag. An access that fails while RF is busy is tried again 10 ms
 * later, not continuously.
 */
#ifndef FW_MAILBOX_H
#define FW_MAILBOX_H

#include <stdint.h>

#include "nfc.h"

typedef enum
{
  FW_MAILBOX_NOTHING,
  FW_MAILBOX_READY,    /* enabled: the phone can send an update */
  FW_MAILBOX_FAILED,   /* enabling failed, reported once; it is tried again every second */
  FW_MAILBOX_MESSAGE,  /* a message has arrived; the next call handles it (a Start for about 1 s) */
  FW_MAILBOX_ANSWERED, /* an answer went out: FwMailbox_Answer() */
} FwMailboxEvent_t;

/* Starts enabling the mailbox. Call FwReceive_Init() first, and write the tag's records before, as
 * the tag refuses user memory writes while the mailbox is enabled. */
void FwMailbox_Init(void);

/* The tag's GPO has pulsed: the phone has written a message. For the interrupt handler. */
void FwMailbox_OnGpo(void);

/* Takes at most one step and returns what happened; call it from the main loop. */
FwMailboxEvent_t FwMailbox_Process(void);

/* The last answer that went out, FW_ANSWER_START or FW_ANSWER_RESULT and its status first */
const uint8_t *FwMailbox_Answer(void);

/* The result of the last try to enable the mailbox */
NfcStatus_t FwMailbox_EnableStatus(void);

#endif /* FW_MAILBOX_H */
