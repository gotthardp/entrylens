// SPDX-License-Identifier: MPL-2.0
/**
 * What uplink.c uses of the LoRaWAN stack's internal API, for the host tests (test_uplink.c).
 */
#ifndef LORAWAN_API_H
#define LORAWAN_API_H

#include <stdint.h>

typedef enum
{
  LWPSTATE_IDLE,
  LWPSTATE_SEND,
} lr1mac_states_t;

lr1mac_states_t lorawan_api_state_get(uint8_t stack_id);

#endif /* LORAWAN_API_H */
