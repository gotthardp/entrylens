// SPDX-License-Identifier: MPL-2.0
/**
 * ST25DV04KC NFC tag (hardware DESIGN.md Section 4.7), through ST's driver (X-CUBE-NFC7).
 */
#ifndef NFC_H
#define NFC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum
{
  NFC_OK,
  NFC_NO_ANSWER,      /* driver start-up failed */
  NFC_SESSION_FAILED, /* the I2C security session did not open */
  NFC_CONFIG_FAILED,  /* a configuration register write failed or did not read back */
  NFC_WRITE_FAILED,   /* a user memory write failed */
  NFC_VERIFY_FAILED,  /* user memory read-back mismatch */
  NFC_NO_RECORD,      /* the tag has no such record */
} NfcStatus_t;

/* Static configuration (firmware DESIGN.md Section 2.3): energy harvesting off, one area over the
 * whole user memory, read-only over RF without password, mailbox mode and the GPO pulse on each
 * RF message, RF configuration locked. Opens the I2C security session with the default password and
 * writes only registers that differ.
 * *changed tells whether anything was written. */
NfcStatus_t Nfc_Configure(bool *changed);

/* Reads IC_REF once; true if the ST25DV04KC answers. An RF access in progress blocks I2C, so
 * a single failure means little. */
bool Nfc_Probe(void);

/* User memory size in bytes; 0 on error. */
uint32_t Nfc_MemSize(void);

/* Writes tag to the start of user memory if it differs, and verifies it. A write disables the
 * mailbox first (MB_EN = 0). */
NfcStatus_t Nfc_WriteTag(const uint8_t *tag, size_t len, bool *changed);

/* Writes text (text_len characters, a version record of Section 2.3.2) over the tag's Text record
 * of the same length starting with prefix and a space, if it differs, and verifies it. A write
 * disables the mailbox first. NFC_NO_RECORD if the tag has no such record. */
NfcStatus_t Nfc_WriteRecord(const char *prefix, const char *text, size_t text_len, bool *changed);

/* Fast transfer mode mailbox (datasheet DS13519 Section 5.1), MB_CTRL_Dyn bits */
#define NFC_MB_EN        0x01U
#define NFC_HOST_PUT_MSG 0x02U
#define NFC_RF_PUT_MSG   0x04U
#define NFC_MB_SIZE      256U

/* Enables the mailbox: MB_MODE = 1 and GPO1 = GPO_EN | RF_PUT_MSG_EN, so the GPO pulses when the
 * phone has written a message, in the I2C security session (static registers, written only if
 * they differ), then MB_EN = 1, which a power-up clears. */
NfcStatus_t Nfc_MailboxEnable(void);

/* Calls callback from the interrupt of the tag's GPO, i.e. when the phone has written a message.
 * For the CubeMX interrupt handlers; the bootloader has its own (boot_hw.h). */
void Nfc_OnGpo(void (*callback)(void));

/* Disables the mailbox: MB_EN = 0 (a dynamic register, no session needed), so the phone sees no
 * transfer in progress. Fails while RF is busy. */
bool Nfc_MailboxDisable(void);

/* Reads MB_CTRL_Dyn. Like every I2C access below, it fails while RF is busy, and while it runs
 * the phone's commands get error 0Fh: call these only after a GPO pulse. */
bool Nfc_MailboxControl(uint8_t *ctrl);

/* Reads the whole message (1 to NFC_MB_SIZE bytes) into data; reading its last byte frees the
 * mailbox for the next RF message. */
bool Nfc_MailboxRead(uint8_t *data, uint16_t *len);

/* Puts a message for the phone (1 to NFC_MB_SIZE bytes); the mailbox must be free. */
bool Nfc_MailboxWrite(const uint8_t *data, uint16_t len);

const char *Nfc_StatusText(NfcStatus_t status);

#endif /* NFC_H */
