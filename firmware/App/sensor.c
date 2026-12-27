// SPDX-License-Identifier: MPL-2.0
/**
 * VL53L8CX operation (sensor.h): a state machine run on every pass of the main loop, which
 * reads each frame and runs the tracker on it.
 */
#include "sensor.h"

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "dev_stats.h"
#include "faults.h"
#include "frame_log.h"
#include "led.h"
#include "main.h"
#include "passages.h"
#include "stm32_timer.h"
#include "sys_app.h"
#include "tof.h"
#include "tracker.h"
#include "uplink.h"
#include "view.h"

#define FREQUENCY_HZ       15U
#define FRAME_TIMEOUT_MS   1000U   /* 15 frames missed */
#define FAST_RETRIES       10U
#define FAST_RETRY_MS      (60U * 1000U)
#define SLOW_RETRY_MS      (60U * 60U * 1000U)
#define PASSES_BEFORE_LOAD 2U      /* lets the stack send the join request first */

typedef enum
{
  STATE_STARTING,  /* waiting for the stack's first passes */
  STATE_LOAD_DUE,
  STATE_RANGING,
  STATE_RETRY_WAIT,
  STATE_OFF        /* image record invalid: not retried */
} State_t;

static State_t state = STATE_STARTING;
static uint8_t passes;
static uint8_t attempts; /* failed attempts since ranging last worked */
static bool reset_rails;  /* false for the first load: the start-up has just reset the sensor */
static uint32_t last_frame_tick;
static UTIL_TIMER_Object_t retry_timer;
static volatile bool retry_due;
static bool retry_deferred;
static bool paused;
static TofFrame_t frame;
static TrackerEvent_t events[TRACKER_MAX_TRACKS];
#ifdef APP_DEVELOPMENT
static TrackerDiag_t diag;
#endif
#ifdef APP_INJECT_TOF_STALL
#define STALL_AFTER_MS 10000U
static bool stalled;
static uint32_t ranging_start_tick;
#endif

static void OnRetry(void *context)
{
  (void)context;
  retry_due = true;
}

static void Fail(uint8_t fault, TofStatus_t status)
{
  uint32_t delay_ms = (attempts < FAST_RETRIES) ? FAST_RETRY_MS : SLOW_RETRY_MS;

  Faults_Set(fault);
  if (attempts < UINT8_MAX)
  {
    attempts++;
  }
  APP_LOG(TS_ON, VLEVEL_M, "VL53L8CX: %s, retry %u in %u min\r\n", Tof_StatusText(status),
          (unsigned)attempts, (unsigned)(delay_ms / 60000U));
  retry_due = false;
  UTIL_TIMER_SetPeriod(&retry_timer, delay_ms);
  UTIL_TIMER_Start(&retry_timer);
  state = STATE_RETRY_WAIT;
}

static void Load(void)
{
  uint32_t start;
  TofStatus_t status;

  /* The start-up has reset the sensor; a retry resets it again. */
  if (reset_rails)
  {
    Board_SensorReset();
  }
  reset_rails = true;

  start = HAL_GetTick();
  status = Tof_Init();
#ifdef APP_INJECT_NO_IMAGE
  status = TOF_WRONG_IMAGE;
#endif
#ifdef APP_INJECT_NOR_ERROR
  static bool nor_failed;
  if (!nor_failed)
  {
    nor_failed = true;
    status = TOF_NOR_ERROR;
  }
#endif
  switch (status)
  {
    case TOF_OK:
      Faults_Clear(FAULT_NOR);
      break;
    case TOF_NO_IMAGE:
    case TOF_WRONG_IMAGE:
      Faults_Set(FAULT_NOR);
      APP_LOG(TS_ON, VLEVEL_M, "VL53L8CX: %s, not started\r\n", Tof_StatusText(status));
      state = STATE_OFF;
      return;
    case TOF_NOR_ERROR:
      Fail(FAULT_NOR, status);
      return;
    default:
      Fail(FAULT_TOF, status);
      return;
  }

  status = Tof_StartRanging(FREQUENCY_HZ);
  if (status != TOF_OK)
  {
    Fail(FAULT_TOF, status);
    return;
  }
  APP_LOG(TS_ON, VLEVEL_M, "VL53L8CX: image loaded in %u ms, ranging\r\n",
          (unsigned)Board_ElapsedMs(start));
  Tracker_ClearTracks(); /* people seen before a gap are gone; the background stays */
  View_Restart();
  FrameLog_Start();
  last_frame_tick = HAL_GetTick();
#ifdef APP_INJECT_TOF_STALL
  ranging_start_tick = last_frame_tick;
  stalled = false;
#endif
  state = STATE_RANGING;
}

/* Reports the blind zones and an obstacle in view (DESIGN.md Section 4.4) */
static void CheckView(void)
{
  bool obstructed = Tracker_Obstacle();

  View_Frame(Tracker_BlindZones());
  if (obstructed != View_Obstructed())
  {
    View_SetObstructed(obstructed);
    APP_LOG(TS_ON, VLEVEL_M, "VL53L8CX: view %s\r\n", obstructed ? "obstructed" : "clear");
  }
}

/* Runs the tracker on the frame; counts, flashes and logs each passage. */
static void Track(void)
{
#ifdef APP_DEVELOPMENT
  TrackerDiag_t *frame_diag = &diag;
#else
  TrackerDiag_t *frame_diag = NULL;
#endif
  uint32_t start = DevStats_Now();
  uint32_t n = Tracker_Process(&frame, events, TRACKER_MAX_TRACKS, frame_diag);

  DevStats_Add(DEV_STATS_TRACK, start);
  CheckView();
  for (uint32_t i = 0U; i < n; i++)
  {
    bool inward = (events[i].direction == TRACKER_INWARD);

    Passages_Count(inward);
    Led_FlashPassage();
    APP_LOG(TS_ON, VLEVEL_M, "Passage %s, height %u mm\r\n", inward ? "inward" : "outward",
            (unsigned)events[i].height_mm);
  }
  if (frame_diag != NULL)  /* after counting, so the line's counters include this frame */
  {
    start = DevStats_Now();
    FrameLog_Frame(frame_diag);
    DevStats_Add(DEV_STATS_LOG, start);
  }
}

static void Range(void)
{
  TofStatus_t status;
  uint32_t start;

#ifdef APP_INJECT_TOF_STALL
  /* Stops the sensor 10 s after each start of ranging, behind the firmware's back */
  if (!stalled && (Board_ElapsedMs(ranging_start_tick) > STALL_AFTER_MS))
  {
    stalled = true;
    APP_LOG(TS_ON, VLEVEL_M, "Injected sensor stall\r\n");
    Tof_StopRanging();
  }
#endif

  if (!Tof_FrameReady())
  {
    if (Board_ElapsedMs(last_frame_tick) > FRAME_TIMEOUT_MS)
    {
      Tof_StopRanging();
      Fail(FAULT_TOF, TOF_NO_FRAME);
    }
    return;
  }

  start = DevStats_Now();
  status = Tof_GetFrame(&frame);
  DevStats_Add(DEV_STATS_READ, start);
  if (status != TOF_OK)
  {
    Tof_StopRanging();
    Fail(FAULT_TOF, status);
    return;
  }
  last_frame_tick = HAL_GetTick();
  DevStats_Frame();
  attempts = 0U;
  if ((Faults_Get() & FAULT_TOF) != 0U)
  {
    Faults_Clear(FAULT_TOF);
    APP_LOG(TS_ON, VLEVEL_M, "VL53L8CX: ranging again\r\n");
  }
  Track();
}

void Sensor_Pause(bool pause)
{
  TofStatus_t status;

  if ((pause == paused) || (state != STATE_RANGING))
  {
    paused = pause;
    return;
  }
  paused = pause;
  if (pause)
  {
    Tof_StopRanging();
    APP_LOG(TS_ON, VLEVEL_M, "VL53L8CX: paused\r\n");
    return;
  }
  status = Tof_StartRanging(FREQUENCY_HZ);
  if (status != TOF_OK)
  {
    Fail(FAULT_TOF, status);
    return;
  }
  Tracker_ClearTracks(); /* as after a reload: people seen before the gap are gone */
  View_Restart();
  last_frame_tick = HAL_GetTick();
  APP_LOG(TS_ON, VLEVEL_M, "VL53L8CX: ranging again\r\n");
}

void Sensor_Process(void)
{
  if (paused)
  {
    return;
  }
  switch (state)
  {
    case STATE_STARTING:
      if (passes == 0U)
      {
        Tracker_Init();
      }
      if (++passes >= PASSES_BEFORE_LOAD)
      {
        UTIL_TIMER_Create(&retry_timer, FAST_RETRY_MS, UTIL_TIMER_ONESHOT, OnRetry, NULL);
        state = STATE_LOAD_DUE;
      }
      break;
    case STATE_LOAD_DUE:
      /* The image load blocks the main loop for about 2 s, so it waits for an idle radio */
      if (Uplink_RadioIdle())
      {
        Load();
      }
      break;
    case STATE_RANGING:
      Range();
      break;
    case STATE_RETRY_WAIT:
      if (!retry_due)
      {
        break;
      }
      if (!Uplink_RadioIdle())
      {
        if (!retry_deferred)
        {
          retry_deferred = true;
          APP_LOG(TS_ON, VLEVEL_M, "VL53L8CX: retry waits for the radio\r\n");
        }
        break;
      }
      retry_due = false;
      retry_deferred = false;
      Load();
      break;
    default:
      break;
  }
}
