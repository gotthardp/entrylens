// SPDX-License-Identifier: MPL-2.0
/**
 * Firmware update transfer (DESIGN.md Section 4.7.2), independent of the NFC transport: takes
 * the phone's messages, applies the detools patch into the NOR staging area as it arrives, checks
 * the staged image (hash and signature) and builds the answers. Used by the bootloader's NFC
 * recovery, which takes only full images, and by the operational firmware.
 */
#ifndef FW_RECEIVE_H
#define FW_RECEIVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fw_image.h"

#define FW_MESSAGE_MAX   249U /* Android's 253-byte NFC-V request less the Write Message overhead */
#define FW_ANSWER_MAX    6U
#define FW_DATA_MAX      (FW_MESSAGE_MAX - 5U)

#define FW_MSG_START     0x01U
#define FW_MSG_DATA      0x02U
#define FW_ANSWER_START  0x81U
#define FW_ANSWER_RESULT 0x82U

/* Where the update's buffers go: the firmware keeps them in SRAM2 (DESIGN.md Section 4.7.2), as its
 * RAM1 is nearly full. SRAM2 is not cleared at start-up. */
#ifdef FW_RECEIVE_IN_SRAM2
#define FW_RECEIVE_RAM __attribute__((section(".RAM2_region,\"aw\",%nobits@")))
#else
#define FW_RECEIVE_RAM
#endif

typedef enum
{
  FW_START_READY = 0,
  FW_START_WRONG_BASE = 1,
  FW_START_TOO_LARGE = 2,
  FW_START_NOR_ERROR = 3,
} FwStartStatus_t;

typedef enum
{
  FW_RESULT_ACCEPTED = 0,
  FW_RESULT_INVALID_PATCH = 1,
  FW_RESULT_BAD_IMAGE = 2, /* wrong hash or signature */
  FW_RESULT_NOR_ERROR = 3,
} FwResult_t;

typedef struct
{
  /* The installed firmware's version, the only base a patch may have; NULL accepts only full
   * images (patches from an empty image), as in the bootloader. */
  const char *version;
  /* Reads the installed image (header included), the base of a patch; NULL without one */
  FwImage_Read_t base_read;
  void *base_context;
  const uint8_t *public_key; /* FW_PUBLIC_KEY_LEN bytes */
} FwReceiveConfig_t;

/* Forgets any transfer. config must stay valid. */
void FwReceive_Init(const FwReceiveConfig_t *config);

/* Handles one message from the phone. Returns the length of the answer written to answer, or 0
 * when the message has none: only a Start and the last Data are answered. A Start of a new
 * transfer erases the staging area first (about 1 s). */
size_t FwReceive_Message(const uint8_t *message, size_t len, uint8_t answer[FW_ANSWER_MAX]);

/* True once a transfer's image has been accepted: it is in the staging area, to be installed. */
bool FwReceive_Accepted(void);

/* The staged image's version, valid when accepted */
const char *FwReceive_Version(void);

#endif /* FW_RECEIVE_H */
