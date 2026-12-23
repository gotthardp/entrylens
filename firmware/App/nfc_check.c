// SPDX-License-Identifier: MPL-2.0
/**
 * ST25DV04KC check (nfc_check.h): the reads run from the main loop, a timer spaces them.
 */
#include "nfc_check.h"

#include <stdint.h>

#include "faults.h"
#include "nfc.h"
#include "stm32_timer.h"
#include "sys_app.h"

#define READS          3U
#define READ_PERIOD_MS 500U /* reads at 0, 0.5 and 1 s */

static UTIL_TIMER_Object_t read_timer;
static volatile bool read_due;
static bool busy;
static uint8_t reads;

static void OnRead(void *context)
{
  (void)context;
  read_due = true;
}

void NfcCheck_Init(void)
{
  UTIL_TIMER_Create(&read_timer, READ_PERIOD_MS, UTIL_TIMER_ONESHOT, OnRead, NULL);
}

void NfcCheck_Start(void)
{
  if (!busy)
  {
    busy = true;
    reads = 0U;
    read_due = true;
  }
}

bool NfcCheck_Busy(void)
{
  return busy;
}

void NfcCheck_Cancel(void)
{
  if (busy)
  {
    UTIL_TIMER_Stop(&read_timer);
    read_due = false;
    busy = false;
    APP_LOG(TS_ON, VLEVEL_M, "NFC check skipped: transfer in progress\r\n");
  }
}

void NfcCheck_Process(void)
{
  if (!busy || !read_due)
  {
    return;
  }
  read_due = false;

#ifdef APP_INJECT_NFC_FAIL
  /* The first check gets no answer */
  static bool first_check_done;
  bool answered = first_check_done && Nfc_Probe();
  if (reads + 1U >= READS)
  {
    first_check_done = true;
  }
#else
  bool answered = Nfc_Probe();
#endif

  if (answered)
  {
    if ((Faults_Get() & FAULT_NFC) != 0U)
    {
      APP_LOG(TS_ON, VLEVEL_M, "ST25DV04KC answers again\r\n");
    }
    Faults_Clear(FAULT_NFC);
    busy = false;
  }
  else if (++reads >= READS)
  {
    if ((Faults_Get() & FAULT_NFC) == 0U)
    {
      APP_LOG(TS_ON, VLEVEL_M, "ST25DV04KC: no answer to %u IC_REF reads\r\n", (unsigned)READS);
    }
    Faults_Set(FAULT_NFC);
    busy = false;
  }
  else
  {
    UTIL_TIMER_Start(&read_timer);
  }
}
