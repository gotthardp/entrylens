// SPDX-License-Identifier: MPL-2.0
/**
 * ST25DV04KC check before an uplink (DESIGN.md Section 4.4): up to 3 IC_REF reads over 1 s, as
 * an RF access blocks I2C. Sets fault bit 2 if none answers, clears it when one does.
 */
#ifndef NFC_CHECK_H
#define NFC_CHECK_H

#include <stdbool.h>

void NfcCheck_Init(void);

/* Starts a check; NfcCheck_Busy() tells when its result is in the fault code. */
void NfcCheck_Start(void);
bool NfcCheck_Busy(void);

/* Called from the main loop. */
void NfcCheck_Process(void);

/* Ends a check without touching the tag and keeps the fault bit as it is, so a waiting uplink goes
 * out. For an NFC transfer, during which only the phone's messages may reach the tag. */
void NfcCheck_Cancel(void);

#endif /* NFC_CHECK_H */
