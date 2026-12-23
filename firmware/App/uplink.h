// SPDX-License-Identifier: MPL-2.0
/**
 * Uplink scheduling (DESIGN.md Section 4.3): the version uplink and the first counter uplink after
 * each join accept, then a counter uplink 30 s after the first change but at least 5 min after the
 * previous one, or 60 min after it; a rejoin when the network stops answering.
 *
 * All functions run in the main loop: Uplink_Process() from App_Process(), the event functions
 * from the stack's event callback in lora_app.c.
 */
#ifndef UPLINK_H
#define UPLINK_H

#include <stdbool.h>
#include <stdint.h>

#define UPLINK_NEVER UINT32_MAX

/* Network state for the development build's stats line */
typedef struct
{
  bool joined;
  uint32_t uplink_age_s;    /* since the last uplink sent, UPLINK_NEVER before the first */
  uint32_t downlink_age_s;  /* since the last downlink, UPLINK_NEVER when not joined */
  uint32_t unanswered;      /* uplinks since the last downlink; a rejoin follows at 64 + 32 */
} UplinkStatus_t;

void Uplink_Init(void);
void Uplink_Process(void);

/* True while the device has a network session. */
bool Uplink_Joined(void);
/* True while the stack has no transmission or receive window in progress. Between a
 * transmission and its receive windows the stack needs the main loop, so blocking work then
 * could make the device miss a downlink. */
bool Uplink_RadioIdle(void);

UplinkStatus_t Uplink_Status(void);

/* Stack events */
void Uplink_OnJoined(void);
void Uplink_OnTxDone(bool sent);

#endif /* UPLINK_H */
