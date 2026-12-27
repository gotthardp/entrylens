// SPDX-License-Identifier: MPL-2.0
/**
 * Host tests of the uplink scheduling (App/uplink.c, DESIGN.md Section 4.3) and the view that the
 * uplinks report (App/view.c, Section 4.4), with a fake LoRaWAN stack and NFC check. The time runs
 * in steps of 100 ms.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "fake_board.h"
#include "faults.h"
#include "fw_version.h"
#include "lorawan_api.h"
#include "nfc_check.h"
#include "passages.h"
#include "smtc_modem_api.h"
#include "test_check.h"
#include "uplink.h"
#include "view.h"

#define STEP_MS   100U
#define AIR_MS    1500U /* from the request to TXDONE */
#define NFC_MS    1000U
#define SECONDS   1000U
#define MINUTES   (60U * SECONDS)
#define NEVER     UINT32_MAX
#define VERSION   2U
#define COUNTERS  1U

static uint32_t now;           /* since Begin() */
static uint32_t nfc_until;     /* the NFC check runs until then */
static uint8_t nfc_finds;      /* fault bits the next finished NFC check sets */
static uint32_t inward, outward;
static uint8_t faults;
static uint32_t frames;        /* requested so far; the last one: */
static uint8_t last_port;
static uint32_t last_time;
static uint32_t last_inward;
static uint8_t last_faults;
static uint8_t last_view;
static uint32_t tx_done_at;    /* NEVER without a frame in the air */
static bool tx_fails;          /* the next TXDONE says "not sent" */
static bool tx_lost;           /* no TXDONE for the next frame */
static int32_t duty_ms;        /* negative: the band is blocked this long */
static uint16_t unanswered;    /* uplinks since the last downlink */
static bool answers;           /* the network sends downlinks */
static uint32_t joins, leaves;

/* The other modules of the firmware */
void Passages_Get(uint32_t *in, uint32_t *out) { *in = inward; *out = outward; }
void Passages_Reset(void) { inward = 0U; outward = 0U; }
uint8_t Faults_Get(void) { return faults; }
void NfcCheck_Start(void) { nfc_until = now + NFC_MS; }
bool NfcCheck_Busy(void) { return now < nfc_until; }

/* The LoRaWAN stack */
lr1mac_states_t lorawan_api_state_get(uint8_t stack_id)
{
  (void)stack_id;
  return (tx_done_at == NEVER) ? LWPSTATE_IDLE : LWPSTATE_SEND;
}

smtc_modem_return_code_t smtc_modem_get_duty_cycle_status(uint8_t stack_id, int32_t *status_ms)
{
  (void)stack_id;
  *status_ms = duty_ms;
  return SMTC_MODEM_RC_OK;
}

smtc_modem_return_code_t smtc_modem_request_uplink(uint8_t stack_id, uint8_t fport, bool confirmed,
                                                   const uint8_t *payload, uint8_t len)
{
  (void)stack_id;
  CHECK(!confirmed);
  CHECK(tx_done_at == NEVER); /* never two frames at once */
  frames++;
  last_port = fport;
  last_time = now;
  if (fport == VERSION)
  {
    CHECK((len == strlen(FW_VERSION)) && (memcmp(payload, FW_VERSION, len) == 0));
  }
  else
  {
    CHECK(len == 12U);
    last_inward = ((uint32_t)payload[0] << 24) | ((uint32_t)payload[1] << 16) |
                  ((uint32_t)payload[2] << 8) | payload[3];
    last_faults = payload[8];
    last_view = payload[9];
    CHECK((((uint32_t)payload[10] << 8) | payload[11]) == 5012U);
  }
  tx_done_at = tx_lost ? NEVER : (now + AIR_MS);
  tx_lost = false;
  return SMTC_MODEM_RC_OK;
}

smtc_modem_return_code_t smtc_modem_lorawan_get_lost_connection_counter(uint8_t stack_id,
                                                                        uint16_t *count)
{
  (void)stack_id;
  *count = unanswered;
  return SMTC_MODEM_RC_OK;
}

smtc_modem_return_code_t smtc_modem_lorawan_get_lost_connection_counter_since_s(uint8_t stack_id,
                                                                                uint32_t *age_s)
{
  (void)stack_id;
  *age_s = 0U;
  return SMTC_MODEM_RC_OK;
}

smtc_modem_return_code_t smtc_modem_leave_network(uint8_t stack_id)
{
  (void)stack_id;
  leaves++;
  return SMTC_MODEM_RC_OK;
}

smtc_modem_return_code_t smtc_modem_join_network(uint8_t stack_id)
{
  (void)stack_id;
  joins++;
  return SMTC_MODEM_RC_OK;
}

static void Run(uint32_t ms)
{
  for (uint32_t end = now + ms; now < end;)
  {
    FakeClock_Advance(STEP_MS);
    now += STEP_MS;
    if ((nfc_finds != 0U) && (now == nfc_until))
    {
      faults |= nfc_finds;
      nfc_finds = 0U;
    }
    if (now == tx_done_at)
    {
      bool sent = !tx_fails;

      tx_fails = false;
      tx_done_at = NEVER;
      unanswered = answers ? 0U : (uint16_t)(unanswered + (sent ? 1U : 0U));
      Uplink_OnTxDone(sent);
    }
    Uplink_Process();
  }
}

/* Runs until the next frame, for max_ms at most; false without one */
static bool Next(uint32_t max_ms)
{
  uint32_t before = frames;

  for (uint32_t ms = 0U; (ms < max_ms) && (frames == before); ms += STEP_MS)
  {
    Run(STEP_MS);
  }
  return frames != before;
}

static bool Near(uint32_t time, uint32_t expected)
{
  return (time >= expected) && (time <= (expected + 5U * SECONDS));
}

/* A joined device after its first version and counter uplinks; returns the latter's time */
static uint32_t Begin(void)
{
  now = 0U;
  nfc_until = 0U;
  nfc_finds = 0U;
  inward = 0U;
  outward = 0U;
  faults = 0U;
  frames = 0U;
  tx_done_at = NEVER;
  tx_fails = false;
  tx_lost = false;
  duty_ms = 0;
  unanswered = 0U;
  answers = true;
  joins = 0U;
  leaves = 0U;
  FakeClock_Reset();
  Uplink_Init();
  Uplink_OnJoined();
  CHECK(Next(MINUTES) && (last_port == VERSION));
  CHECK(Next(MINUTES) && (last_port == COUNTERS));
  Run(AIR_MS);
  return last_time;
}

static void TestHeartbeat(void)
{
  uint32_t first = Begin();

  /* Nothing changes: a counter uplink every 60 min */
  CHECK(Next(70U * MINUTES) && (last_port == COUNTERS));
  CHECK(Near(last_time, first + 60U * MINUTES));
  first = last_time;
  CHECK(Next(70U * MINUTES) && Near(last_time, first + 60U * MINUTES));
}

static void TestPassages(void)
{
  uint32_t first = Begin();
  uint32_t passage;

  /* Soon after an uplink: 5 min after it, with the passages until then */
  Run(10U * SECONDS);
  inward++;
  Run(2U * MINUTES);
  inward++;
  CHECK(Next(10U * MINUTES) && Near(last_time, first + 5U * MINUTES));
  CHECK(last_inward == 2U);

  /* Later than 5 min after the last uplink: 30 s after the first passage, as one group */
  Run(12U * MINUTES);
  passage = now;
  inward++;
  Run(20U * SECONDS);
  inward++;
  CHECK(Next(10U * MINUTES) && Near(last_time, passage + 30U * SECONDS));
  CHECK(last_inward == 4U);

  /* The heartbeat counts from the last counter uplink */
  first = last_time;
  CHECK(Next(70U * MINUTES) && Near(last_time, first + 60U * MINUTES));

  /* A passage while the frame is in the air belongs to the next report */
  inward++;
  CHECK(Next(10U * MINUTES) && (last_inward == 5U));
  inward++;
  first = last_time;
  CHECK(Next(10U * MINUTES) && (last_inward == 6U) && Near(last_time, first + 5U * MINUTES));
}

static void TestFaults(void)
{
  uint32_t first = Begin();

  /* A fault that comes and goes within the group wait is not reported */
  Run(10U * MINUTES);
  faults = FAULT_TOF;
  Run(5U * SECONDS);
  faults = 0U;
  CHECK(Next(70U * MINUTES) && Near(last_time, first + 60U * MINUTES));

  /* One that the 5-minute NFC check finds is, 30 s later */
  first = last_time;
  Run(AIR_MS);
  nfc_finds = FAULT_NFC;
  CHECK(Next(70U * MINUTES) && (last_faults == FAULT_NFC));
  CHECK(Near(last_time, first + 5U * MINUTES + 30U * SECONDS));
}

/* The last so many zones, so that zone 63 is among them */
static uint64_t Zones(uint32_t n)
{
  return (n == 0U) ? 0U : (UINT64_MAX << (64U - n));
}

/* 10 s in which so many zones have no reading in so many frames, spread over the time */
static void Blind(uint32_t zones, uint32_t in_frames)
{
  for (uint32_t f = 0U; f < VIEW_FRAMES; f++)
  {
    View_Frame((((f * in_frames) % VIEW_FRAMES) < in_frames) ? Zones(zones) : 0U);
  }
}

/* 10 s in which so many zones never have a reading */
static void AllBlind(uint32_t zones)
{
  Blind(zones, VIEW_FRAMES);
}

static void TestView(void)
{
  uint32_t first;

  /* A zone is blind without a reading in more than a third of the frames; full at 63 */
  View_Restart();
  View_Frame(UINT64_MAX); /* the first frame of a start of ranging does not count */
  Blind(64U, 50U);
  CHECK(View_Blind() == 0U);
  Blind(3U, 51U);
  CHECK(View_Blind() == 3U);
  AllBlind(1U);
  CHECK(View_Blind() == 1U);
  AllBlind(64U);
  CHECK(View_Blind() == VIEW_BLIND_MAX);

  /* Another zone in each frame: flicker, although there is always one without a reading */
  for (uint32_t f = 0U; f < VIEW_FRAMES; f++)
  {
    View_Frame(1ULL << (f % 64U));
  }
  CHECK(View_Blind() == 0U);

  /* Unfinished 10 s before a start of ranging do not count */
  for (uint32_t f = 0U; f < (VIEW_FRAMES - 1U); f++)
  {
    View_Frame(UINT64_MAX);
  }
  View_Restart();
  View_Frame(UINT64_MAX);
  AllBlind(0U);
  CHECK(View_Blind() == 0U);
  (void)View_Report();
  View_Sent();

  /* An uplink reports the worst 10 s since the last one; they are no reason for an uplink */
  first = Begin();
  AllBlind(40U);
  AllBlind(2U);
  CHECK(Next(70U * MINUTES) && (last_view == 40U) && Near(last_time, first + 60U * MINUTES));

  /* What comes while it is in the air belongs to the next one */
  AllBlind(5U);
  CHECK(Next(70U * MINUTES) && (last_view == 5U));
  CHECK(Next(70U * MINUTES) && (last_view == 0U));

  /* One that was not sent is reported again, with what came since */
  Run(10U * MINUTES);
  AllBlind(7U);
  tx_fails = true;
  inward++;
  CHECK(Next(MINUTES) && (last_view == 7U));
  AllBlind(6U);
  CHECK(Next(MINUTES) && (last_view == 7U));
  CHECK(Next(70U * MINUTES) && (last_view == 0U));

  /* An obstructed view is reported 30 s later, and so is its end */
  Run(10U * MINUTES);
  View_SetObstructed(true);
  CHECK(Next(MINUTES) && (last_view == VIEW_OBSTRUCTED) && (last_faults == 0U));
  first = last_time;
  View_SetObstructed(false);
  CHECK(Next(10U * MINUTES) && (last_view == 0U) && Near(last_time, first + 5U * MINUTES));
}

static void TestLostFrames(void)
{
  uint32_t first;

  /* Not sent: requested again */
  (void)Begin();
  Run(10U * MINUTES);
  tx_fails = true;
  inward++;
  CHECK(Next(MINUTES));
  first = last_time;
  CHECK(Next(MINUTES) && (last_inward == 1U) && Near(last_time, first + AIR_MS));

  /* No TXDONE at all: dropped and requested again after 5 to 10 min */
  Run(10U * MINUTES);
  tx_lost = true;
  inward++;
  CHECK(Next(MINUTES));
  first = last_time;
  CHECK(Next(20U * MINUTES) && (last_port == COUNTERS) && (last_inward == 2U));
  CHECK((last_time - first >= 5U * MINUTES) && (last_time - first <= 11U * MINUTES));
}

static void TestDutyCycle(void)
{
  uint32_t passage;

  (void)Begin();
  Run(10U * MINUTES);
  duty_ms = -90000;
  passage = now;
  inward++;
  Run(40U * SECONDS);
  duty_ms = 0;
  inward++;
  /* It waits for the band, then carries the counters of that moment */
  CHECK(Next(10U * MINUTES) && Near(last_time, passage + 120U * SECONDS));
  CHECK(last_inward == 2U);
}

static void TestRejoin(void)
{
  uint32_t sent = 0U;

  (void)Begin();
  CHECK(Uplink_Joined());
  answers = false;
  while ((sent < 200U) && (leaves == 0U))
  {
    inward++;
    CHECK(Next(70U * MINUTES));
    sent++;
    Run(AIR_MS + STEP_MS);
  }
  /* 64 + 32 uplinks without a downlink (EU868's ADR_ACK_LIMIT and ADR_ACK_DELAY) */
  CHECK(sent == 96U);
  CHECK((leaves == 1U) && (joins == 1U));
  CHECK(!Uplink_Joined());
  CHECK(inward == 0U); /* the counters restart with the frame counter */

  /* Nothing is sent until the network accepts; then the version and the counters */
  inward++;
  CHECK(!Next(120U * MINUTES));
  unanswered = 0U;
  answers = true;
  Uplink_OnJoined();
  CHECK(Next(MINUTES) && (last_port == VERSION));
  CHECK(Next(MINUTES) && (last_port == COUNTERS) && (last_inward == 1U));
}

void TestUplink(void)
{
  TestHeartbeat();
  TestPassages();
  TestFaults();
  TestView();
  TestLostFrames();
  TestDutyCycle();
  TestRejoin();
}
