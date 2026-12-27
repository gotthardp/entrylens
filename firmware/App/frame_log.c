// SPDX-License-Identifier: MPL-2.0
/**
 * JSON lines of the development build (frame_log.h), written without printf, as a line of up to
 * 1400 characters must not go through the trace's format buffer.
 */
#include "frame_log.h"

#ifdef APP_DEVELOPMENT

#include <stdint.h>

#include "faults.h"
#include "passages.h"
#include "stm32_adv_trace.h"
#include "view.h"

/* Longest line: n, 64 heights of up to 5 characters, 64 regions, 8 tracks, counters and faults,
 * the still, obstacle and blind counts, 64 background distances, with separators; about 1350
 * characters */
#define LINE_MAX        1400U
#define BG_EVERY_FRAMES 15U   /* background once per second at 15 Hz */

static uint32_t frame_no;
static uint32_t dropped; /* lines the trace FIFO had no room for, since start-up */
static char line[LINE_MAX];

static uint32_t AppendText(uint32_t pos, const char *text)
{
  while ((*text != '\0') && (pos < LINE_MAX))
  {
    line[pos++] = *text++;
  }
  return pos;
}

static uint32_t AppendUint(uint32_t pos, uint32_t value)
{
  char digits[10];
  uint32_t n = 0U;

  do
  {
    digits[n++] = (char)('0' + (value % 10U));
    value /= 10U;
  } while (value != 0U);
  while ((n > 0U) && (pos < LINE_MAX))
  {
    line[pos++] = digits[--n];
  }
  return pos;
}

static uint32_t AppendInt(uint32_t pos, int32_t value)
{
  if ((value < 0) && (pos < LINE_MAX))
  {
    line[pos++] = '-';
  }
  /* The magnitude in unsigned arithmetic, so INT32_MIN works too */
  return AppendUint(pos, (value < 0) ? (0U - (uint32_t)value) : (uint32_t)value);
}

/* Sent unformatted, so the line needs no space in the trace's format buffer */
static void Send(uint32_t len)
{
  if (UTIL_ADV_TRACE_Send((const uint8_t *)line, (uint16_t)len) != UTIL_ADV_TRACE_OK)
  {
    dropped++;
  }
}

void FrameLog_Start(void)
{
  frame_no = 0U;
}

static uint32_t AppendArray(uint32_t pos, const char *key, const int16_t *values)
{
  pos = AppendText(pos, key);
  for (uint32_t zone = 0U; zone < TOF_ZONES; zone++)
  {
    if (zone != 0U)
    {
      pos = AppendText(pos, ",");
    }
    pos = AppendInt(pos, values[zone]);
  }
  return AppendText(pos, "]");
}

void FrameLog_Frame(const TrackerDiag_t *diag)
{
  static int16_t values[TOF_ZONES];
  bool first = true;
  uint32_t inward;
  uint32_t outward;
  uint32_t pos = AppendText(0U, "{\"n\":");

  pos = AppendUint(pos, frame_no);
  pos = AppendArray(pos, ",\"h\":[", diag->height_mm);
  for (uint32_t zone = 0U; zone < TOF_ZONES; zone++)
  {
    values[zone] = diag->region[zone];
  }
  pos = AppendArray(pos, ",\"r\":[", values);
  pos = AppendText(pos, ",\"tr\":[");
  for (uint32_t slot = 0U; slot < TRACKER_MAX_TRACKS; slot++)
  {
    const TrackerTrack_t *track = Tracker_Track(slot);

    if (!track->active)
    {
      continue;
    }
    pos = AppendText(pos, first ? "{\"s\":" : ",{\"s\":");
    first = false;
    pos = AppendUint(pos, slot);
    pos = AppendText(pos, ",\"cx\":");
    pos = AppendInt(pos, (int32_t)((track->cx * 10.0f) + 0.5f));
    pos = AppendText(pos, ",\"cy\":");
    pos = AppendInt(pos, (int32_t)((track->cy * 10.0f) + 0.5f));
    pos = AppendText(pos, ",\"h\":");
    pos = AppendUint(pos, (uint32_t)track->height_mm);
    pos = AppendText(pos, ",\"lost\":");
    pos = AppendUint(pos, track->lost);
    pos = AppendText(pos, "}");
  }
  pos = AppendText(pos, "]");
  Passages_Get(&inward, &outward);
  pos = AppendText(pos, ",\"c\":[");
  pos = AppendUint(pos, inward);
  pos = AppendText(pos, ",");
  pos = AppendUint(pos, outward);
  pos = AppendText(pos, ",");
  pos = AppendUint(pos, Faults_Get());
  pos = AppendText(pos, "],\"st\":");
  pos = AppendUint(pos, Tracker_StillFrames());
  pos = AppendText(pos, ",\"ob\":");
  pos = AppendUint(pos, Tracker_ObstacleFrames());
  pos = AppendText(pos, ",\"bl\":");
  pos = AppendUint(pos, View_Blind());
  if ((frame_no % BG_EVERY_FRAMES) == 0U)
  {
    for (uint32_t zone = 0U; zone < TOF_ZONES; zone++)
    {
      values[zone] = Tracker_BackgroundMm(zone);
    }
    pos = AppendArray(pos, ",\"bg\":[", values);
  }
  pos = AppendText(pos, "}\r\n");
  frame_no++;
  Send(pos);
}

static uint32_t AppendPair(uint32_t pos, const char *key, uint32_t first, uint32_t second)
{
  pos = AppendText(pos, key);
  pos = AppendUint(pos, first);
  pos = AppendText(pos, ",");
  pos = AppendUint(pos, second);
  return AppendText(pos, "]");
}

/* Seconds, or -1 for UPLINK_NEVER */
static int32_t AgeOrNone(uint32_t age_s)
{
  return (age_s == UPLINK_NEVER) ? -1 : (int32_t)(age_s & 0x7FFFFFFFU);
}

void FrameLog_Stats(const FrameLogStats_t *stats)
{
  uint32_t pos = AppendText(0U, "{\"stats\":{\"frames\":");

  pos = AppendUint(pos, stats->frames);
  pos = AppendText(pos, ",\"ints\":");
  pos = AppendUint(pos, stats->interrupts);
  pos = AppendPair(pos, ",\"read_us\":[", stats->avg_us[DEV_STATS_READ],
                   stats->max_us[DEV_STATS_READ]);
  pos = AppendPair(pos, ",\"track_us\":[", stats->avg_us[DEV_STATS_TRACK],
                   stats->max_us[DEV_STATS_TRACK]);
  pos = AppendPair(pos, ",\"log_us\":[", stats->avg_us[DEV_STATS_LOG],
                   stats->max_us[DEV_STATS_LOG]);
  pos = AppendText(pos, ",\"work_pm\":");
  pos = AppendUint(pos, stats->work_permille);
  pos = AppendText(pos, ",\"stack\":");
  pos = AppendUint(pos, stats->stack_bytes);
  pos = AppendText(pos, ",\"stack_free\":");
  pos = AppendUint(pos, stats->stack_free_bytes);
  pos = AppendText(pos, ",\"dropped\":");
  pos = AppendUint(pos, dropped);
  pos = AppendText(pos, ",\"overflows\":");
  pos = AppendUint(pos, stats->pair_overflows);
  pos = AppendText(pos, ",\"v5_mv\":");
  pos = AppendUint(pos, stats->v5_mv);
  pos = AppendText(pos, ",\"vdda_mv\":");
  pos = AppendUint(pos, stats->vdda_mv);
  pos = AppendText(pos, ",\"joined\":");
  pos = AppendUint(pos, stats->network.joined ? 1U : 0U);
  pos = AppendText(pos, ",\"ul_s\":");
  pos = AppendInt(pos, AgeOrNone(stats->network.uplink_age_s));
  pos = AppendText(pos, ",\"dl_s\":");
  pos = AppendInt(pos, AgeOrNone(stats->network.downlink_age_s));
  pos = AppendText(pos, ",\"no_dl\":");
  pos = AppendUint(pos, stats->network.unanswered);
  pos = AppendText(pos, "}}\r\n");
  Send(pos);
}

#else

void FrameLog_Start(void)
{
}

void FrameLog_Frame(const TrackerDiag_t *diag)
{
  (void)diag;
}

void FrameLog_Stats(const FrameLogStats_t *stats)
{
  (void)stats;
}

#endif /* APP_DEVELOPMENT */
