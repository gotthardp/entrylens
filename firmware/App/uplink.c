// SPDX-License-Identifier: MPL-2.0
/**
 * Uplink scheduling (DESIGN.md Section 4.3).
 *
 * Frames are built only when the stack can send them at once, so each carries the counters
 * current at sending: a frame is requested only when no other is in flight and the band has
 * duty-cycle time left. Timer callbacks run in the RTC alarm interrupt and only set flags; all
 * stack calls are made from Uplink_Process() in the main loop.
 */
#include "uplink.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "board.h"
#include "bytes.h"
#include "faults.h"
#include "fw_version.h"
#include "lorawan_api.h"
#include "main.h"
#include "nfc_check.h"
#include "passages.h"
#include "smtc_modem_api.h"
#include "stm32_timer.h"
#include "sys_app.h"
#include "view.h"

#define STACK_ID              0U  /* as in lora_app.c */
#define COUNTERS_PORT         1U
#define VERSION_PORT          2U
#define VERSION_MAX_LEN       32U
#define COUNTERS_LEN          12U

#ifdef APP_INJECT_FAST_UPLINKS
/* Test build: an uplink every 30 s and short ADR_ACK limits, so the lost-network detection and
 * the rejoin can be tested in minutes; a network that keeps the session answers the ADRACKReq.
 * Every check is a heartbeat, so the group wait makes no difference. */
#define CHECK_PERIOD_MS       (30U * 1000U)
#define HEARTBEAT_CHECKS      1U
#define ADR_ACK_LIMIT         4U
#define ADR_ACK_DELAY         2U
#else
#define CHECK_PERIOD_MS       (5U * 60U * 1000U)
#define HEARTBEAT_CHECKS      12U /* 60 min */
#define ADR_ACK_LIMIT         64U /* EU868 defaults */
#define ADR_ACK_DELAY         32U
#endif
#define GROUP_WAIT_MS         (30U * 1000U) /* for more passages after the first */
#define IN_FLIGHT_MAX_CHECKS  2U  /* a frame without TXDONE is dropped after 5 to 10 min */
#define RETRY_MS              (10U * 1000U)
#define WAIT_MARGIN_MS        100U

/* With ADR on, a network that keeps the session answers within ADR_ACK_LIMIT + ADR_ACK_DELAY
 * uplinks. */
#define REJOIN_AFTER_UPLINKS  (ADR_ACK_LIMIT + ADR_ACK_DELAY)

/* The wait for a group of passages: it opens at the first change since the last counter uplink,
 * and a changed report is sent only after it closes. */
typedef enum
{
  GROUP_NONE,   /* no change seen since the last counter uplink */
  GROUP_OPEN,   /* waiting GROUP_WAIT_MS for more passages */
  GROUP_CLOSED  /* the wait is over */
} Group_t;

typedef enum
{
  FRAME_NONE,
  FRAME_VERSION,
  FRAME_COUNTERS
} Frame_t;

typedef struct
{
  uint32_t inward;
  uint32_t outward;
  uint8_t faults;
  bool obstructed; /* the number of blind zones is no reason for an uplink */
} Report_t;

static UTIL_TIMER_Object_t check_timer;
static UTIL_TIMER_Object_t wait_timer;
static UTIL_TIMER_Object_t group_timer;
static volatile bool check_due;
static volatile bool waiting;
static volatile bool group_due;

static bool joined;
static bool version_pending;
static bool counters_pending;
static bool rejoin_due;
static bool decide_pending; /* a check waits for the NFC check, as its result may change */
static Group_t group = GROUP_NONE;
static Frame_t in_flight = FRAME_NONE;
static uint8_t in_flight_checks;
static uint8_t checks_since_uplink;
static Report_t reported; /* contents of the last counter uplink that was sent */
static Report_t requested; /* contents of the counter uplink in flight */
static bool uplink_sent;   /* an uplink was sent since start-up */
static uint32_t uplink_tick; /* HAL tick of the last uplink sent */

static void OnCheck(void *context)
{
  (void)context;
  check_due = true;
}

static void OnWaitOver(void *context)
{
  (void)context;
  waiting = false;
}

static void OnGroupOver(void *context)
{
  (void)context;
  group_due = true;
}

static void Wait(uint32_t ms)
{
  waiting = true;
  UTIL_TIMER_SetPeriod(&wait_timer, ms);
  UTIL_TIMER_Start(&wait_timer);
}

static void OpenGroup(void)
{
  group = GROUP_OPEN;
  UTIL_TIMER_Start(&group_timer);
}

static void ResetGroup(void)
{
  group = GROUP_NONE;
  group_due = false;
  UTIL_TIMER_Stop(&group_timer);
}

static Report_t CurrentReport(void)
{
  Report_t r;

  Passages_Get(&r.inward, &r.outward);
  r.faults = Faults_Get();
  r.obstructed = View_Obstructed();
  return r;
}

static bool Changed(void)
{
  Report_t now = CurrentReport();

  return (now.inward != reported.inward) || (now.outward != reported.outward) ||
         (now.faults != reported.faults) || (now.obstructed != reported.obstructed);
}

/* Returns true, and waits, while the duty cycle leaves the band no time. */
static bool BandBlocked(void)
{
  int32_t status_ms = 0;

  if ((smtc_modem_get_duty_cycle_status(STACK_ID, &status_ms) != SMTC_MODEM_RC_OK) ||
      (status_ms >= 0))
  {
    return false;
  }
  APP_LOG(TS_ON, VLEVEL_M, "Duty cycle: waiting %u s\r\n", (unsigned)(-status_ms / 1000));
  Wait((uint32_t)(-status_ms) + WAIT_MARGIN_MS);
  return true;
}

static bool Request(uint8_t port, const uint8_t *payload, uint8_t len)
{
  smtc_modem_return_code_t rc = smtc_modem_request_uplink(STACK_ID, port, false, payload, len);

  if (rc != SMTC_MODEM_RC_OK)
  {
    APP_LOG(TS_ON, VLEVEL_M, "Uplink on FPort %u refused: %u\r\n", port, (unsigned)rc);
    Wait(RETRY_MS);
    return false;
  }
  in_flight_checks = 0U;
  return true;
}

static void SendVersion(void)
{
  const char *version = FW_VERSION;
  size_t len = strlen(version);

  if (len > VERSION_MAX_LEN)
  {
    len = VERSION_MAX_LEN;
  }
  if (Request(VERSION_PORT, (const uint8_t *)version, (uint8_t)len))
  {
    APP_LOG(TS_ON, VLEVEL_M, "Uplink: version %s\r\n", version);
    version_pending = false;
    in_flight = FRAME_VERSION;
  }
}

static void SendCounters(void)
{
  uint8_t payload[COUNTERS_LEN];
  uint32_t v5_mv = 0U;
  uint32_t vdda_mv = 0U;
  Report_t r = CurrentReport();
  uint8_t view = View_Report();

  if (!Board_Read5V(&v5_mv, &vdda_mv))
  {
    v5_mv = 0U;
    vdda_mv = 0U;
  }
  if (v5_mv > UINT16_MAX)
  {
    v5_mv = UINT16_MAX;
  }
  Bytes_PutBe32(&payload[0], r.inward);
  Bytes_PutBe32(&payload[4], r.outward);
  payload[8] = r.faults;
  payload[9] = view;
  payload[10] = (uint8_t)(v5_mv >> 8);
  payload[11] = (uint8_t)v5_mv;

  if (Request(COUNTERS_PORT, payload, sizeof(payload)))
  {
    APP_LOG(TS_ON, VLEVEL_M,
            "Uplink: inward %u outward %u faults %u obstructed %u blind %u +5V %u mV VDDA %u mV\r\n",
            (unsigned)r.inward, (unsigned)r.outward, (unsigned)r.faults, r.obstructed ? 1U : 0U,
            (unsigned)(view & VIEW_BLIND_MAX), (unsigned)v5_mv, (unsigned)vdda_mv);
    requested = r;
    counters_pending = false;
    in_flight = FRAME_COUNTERS;
    ResetGroup();
  }
}

/* DESIGN.md Section 4.3: a rejoin restarts the frame counter, so the passage counters restart
 * with it. */
static void Rejoin(void)
{
  joined = false;
  version_pending = false;
  counters_pending = false;
  decide_pending = false;
  in_flight = FRAME_NONE;
  UTIL_TIMER_Stop(&check_timer);
  UTIL_TIMER_Stop(&wait_timer);
  check_due = false;
  waiting = false;
  ResetGroup();
  Passages_Reset();

  if ((smtc_modem_leave_network(STACK_ID) != SMTC_MODEM_RC_OK) ||
      (smtc_modem_join_network(STACK_ID) != SMTC_MODEM_RC_OK))
  {
    APP_LOG(TS_ON, VLEVEL_M, "Rejoin refused\r\n");
    Error_Handler(); /* ends in a watchdog reset, which also rejoins */
  }
}

void Uplink_Init(void)
{
  UTIL_TIMER_Create(&check_timer, CHECK_PERIOD_MS, UTIL_TIMER_PERIODIC, OnCheck, NULL);
  UTIL_TIMER_Create(&wait_timer, RETRY_MS, UTIL_TIMER_ONESHOT, OnWaitOver, NULL);
  UTIL_TIMER_Create(&group_timer, GROUP_WAIT_MS, UTIL_TIMER_ONESHOT, OnGroupOver, NULL);
}

bool Uplink_Joined(void)
{
  return joined;
}

bool Uplink_RadioIdle(void)
{
  return lorawan_api_state_get(STACK_ID) == LWPSTATE_IDLE;
}

UplinkStatus_t Uplink_Status(void)
{
  UplinkStatus_t status = {joined, UPLINK_NEVER, UPLINK_NEVER, 0U};
  uint16_t unanswered = 0U;

  if (uplink_sent)
  {
    status.uplink_age_s = Board_ElapsedMs(uplink_tick) / 1000U;
  }
  if (joined
      && (smtc_modem_lorawan_get_lost_connection_counter_since_s(STACK_ID, &status.downlink_age_s)
          != SMTC_MODEM_RC_OK))
  {
    status.downlink_age_s = UPLINK_NEVER;
  }
  if (joined
      && (smtc_modem_lorawan_get_lost_connection_counter(STACK_ID, &unanswered)
          == SMTC_MODEM_RC_OK))
  {
    status.unanswered = unanswered;
  }
  return status;
}

/* CHECK_PERIOD_MS is over: the NFC check, whose result may change the report, then Decide() */
static void StartCheck(void)
{
  if (checks_since_uplink < UINT8_MAX)
  {
    checks_since_uplink++;
  }
  NfcCheck_Start();
  decide_pending = true;
  if ((in_flight != FRAME_NONE) && (++in_flight_checks >= IN_FLIGHT_MAX_CHECKS))
  {
    APP_LOG(TS_ON, VLEVEL_M, "Uplink: no TXDONE, dropped\r\n");
    counters_pending = counters_pending || (in_flight == FRAME_COUNTERS);
    version_pending = version_pending || (in_flight == FRAME_VERSION);
    in_flight = FRAME_NONE;
  }
}

/* Whether a counter uplink is due: as a heartbeat, or with a changed report once both the group
 * wait and CHECK_PERIOD_MS since the last counter uplink are over, whichever ends later. */
static void Decide(void)
{
  if (checks_since_uplink >= HEARTBEAT_CHECKS)
  {
    counters_pending = true;
  }
  else if (!Changed())
  {
    if (group == GROUP_CLOSED)
    {
      group = GROUP_NONE; /* a fault that came and went */
    }
  }
  else if (group == GROUP_NONE)
  {
    OpenGroup(); /* a change found by the NFC check */
  }
  else if ((group == GROUP_CLOSED) && (checks_since_uplink >= 1U))
  {
    counters_pending = true;
  }
  else
  {
    /* the group wait or the period since the last uplink is not over yet */
  }
}

/* Sends a pending frame once the stack can send it at once, the version first */
static void SendPending(void)
{
  if ((in_flight != FRAME_NONE) || waiting || !(version_pending || counters_pending))
  {
    return;
  }
  if (!version_pending && NfcCheck_Busy())
  {
    return; /* the counter uplink carries the result */
  }
  if (BandBlocked())
  {
    return;
  }
  if (version_pending)
  {
    SendVersion();
  }
  else
  {
    SendCounters();
  }
}

void Uplink_Process(void)
{
  if (rejoin_due)
  {
    rejoin_due = false;
    Rejoin();
  }
  if (!joined)
  {
    return;
  }
  if (check_due)
  {
    check_due = false;
    StartCheck();
  }
  if (group_due)
  {
    group_due = false;
    group = GROUP_CLOSED;
    NfcCheck_Start();
    decide_pending = true;
  }
  /* The first passage or fault change since the last counter uplink opens the group wait. While
   * a counter uplink is pending or in flight, `reported` is not yet updated. */
  if ((group == GROUP_NONE) && (in_flight != FRAME_COUNTERS) && !counters_pending && Changed())
  {
    OpenGroup();
  }
  if (decide_pending && !NfcCheck_Busy())
  {
    decide_pending = false;
    Decide();
  }
  SendPending();
}

void Uplink_OnJoined(void)
{
  joined = true;
  version_pending = true;
  counters_pending = true;
  in_flight = FRAME_NONE;
  checks_since_uplink = 0U;
  check_due = false;
  decide_pending = false;
  ResetGroup();
  NfcCheck_Start();
  UTIL_TIMER_Start(&check_timer);
#ifdef APP_INJECT_FAST_UPLINKS
  (void)smtc_modem_set_adr_ack_limit_delay(STACK_ID, ADR_ACK_LIMIT, ADR_ACK_DELAY);
#endif
}

void Uplink_OnTxDone(bool sent)
{
  uint16_t no_downlink = 0U;

  if (sent)
  {
    uplink_sent = true;
    uplink_tick = HAL_GetTick();
  }
  if (in_flight == FRAME_COUNTERS)
  {
    if (sent)
    {
      reported = requested;
      View_Sent();
      checks_since_uplink = 0U;
      /* the checks and the heartbeat count from the last counter uplink */
      UTIL_TIMER_Stop(&check_timer);
      UTIL_TIMER_Start(&check_timer);
    }
    else
    {
      counters_pending = true;
    }
  }
  else if ((in_flight == FRAME_VERSION) && !sent)
  {
    version_pending = true;
  }
  in_flight = FRAME_NONE;

  if (smtc_modem_lorawan_get_lost_connection_counter(STACK_ID, &no_downlink) != SMTC_MODEM_RC_OK)
  {
    return;
  }
#ifdef APP_INJECT_FAST_UPLINKS
  APP_LOG(TS_ON, VLEVEL_M, "Uplinks without downlink: %u\r\n", (unsigned)no_downlink);
#endif
  if (no_downlink >= REJOIN_AFTER_UPLINKS)
  {
    APP_LOG(TS_ON, VLEVEL_M, "No downlink for %u uplinks, rejoining\r\n", (unsigned)no_downlink);
    rejoin_due = true;
  }
}
