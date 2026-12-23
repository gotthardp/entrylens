// SPDX-License-Identifier: MPL-2.0
/**
 * Firmware update over NFC (DESIGN.md Section 4.7): receives the phone's transfer through the
 * tag's mailbox into the NOR staging area (Board/fw_receive.c) and restarts into the bootloader,
 * which installs it.
 */
#ifndef FW_UPDATE_H
#define FW_UPDATE_H

#include <stdbool.h>
#include <stdint.h>

/* Disables the mailbox, which clears what a previous run or the bootloader left in it, and starts
 * enabling it (retried while RF is busy). Call after the tag records are written (Section 4.1
 * step 4), as the tag refuses user memory writes while the mailbox is enabled. dev_eui is for a
 * tag without the version records, which gets the whole NDEF message. */
void FwUpdate_Init(const uint8_t dev_eui[8]);

/* Called from the main loop: reads the phone's messages after the tag's GPO pulse, answers, ends
 * a transfer 3 s after its last message, and restarts 2 s after an accepted image. */
void FwUpdate_Process(void);

/* True during a transfer: ranging is paused and the NFC check skipped, as only the phone's
 * messages may reach the tag. */
bool FwUpdate_Active(void);

#endif /* FW_UPDATE_H */
