// SPDX-License-Identifier: MPL-2.0
/**
 * Setup firmware (DESIGN.md Section 2): runs the setup steps once, logs them on the service UART
 * and then shows the result on the status LED (step 10).
 *
 * main() calls MX_LoRaWAN_Init() and MX_LoRaWAN_Process(); in this target they come from here
 * instead of the LoRaWAN application, so the CubeMX-generated main.c serves both firmwares.
 * The setup firmware never enters low-power modes: it does not run the sequencer.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "crc.h"
#include "hex.h"
#include "main.h"
#include "setup_steps.h"
#include "sys_app.h"
#include "appsetup_version.h"

#define LED_PASS_PERIOD_MS 1000U
#define LED_PASS_GREEN_MS  900U  /* lopsided, so a board with swapped LED colours is rejected */

#define LOG_LINE_SIZE 160U
#define DETAILS_SIZE  128U

/* Development builds name their test options (CMakeLists.txt); the station refuses them */
#ifdef APPSETUP_TEST_BUILD
#define BUILD_TEST_FIELD " TEST " APPSETUP_TEST_BUILD
#else
#define BUILD_TEST_FIELD ""
#endif

extern IWDG_HandleTypeDef hiwdg;

static bool watchdog_reset;
static bool tests_done;
static bool tests_passed;

/* Formats one line; returns its length. */
static size_t FormatLine(char *line, size_t size, const char *format, va_list args)
{
  int len = vsnprintf(line, size, format, args);

  return (len < 0) ? 0U : (((size_t)len < size) ? (size_t)len : (size - 1U));
}

/* Logs one line; waits while the trace FIFO is full, so no line is lost. */
static void Log(const char *format, ...)
{
  char line[LOG_LINE_SIZE];
  va_list args;

  va_start(args, format);
  (void)FormatLine(line, sizeof(line), format, args);
  va_end(args);
  APP_PPRINTF("%s\r\n", line);
}

/* Logs one line followed by " C" and the CRC-16/MODBUS of the text before it, so the station
 * detects a corrupted DEVEUI or KEY line (the debug probe's UART is not reliable). */
static void LogChecked(const char *format, ...)
{
  char line[LOG_LINE_SIZE];
  va_list args;
  size_t len;

  va_start(args, format);
  len = FormatLine(line, sizeof(line), format, args);
  va_end(args);
  APP_PPRINTF("%s C%04X\r\n", line, Crc16Modbus((const uint8_t *)line, len));
}

static void RunSteps(void)
{
  uint16_t passed = 0U;
  char failed[32] = "";
  const DeviceConfig_t *identity;

  for (size_t i = 0U; i < setup_step_count; i++)
  {
    const SetupStep_t *step = &setup_steps[i];
    char details[DETAILS_SIZE] = "";
    const char *result;

    if ((passed & step->needs) != step->needs)
    {
      result = "SKIP";
    }
    else
    {
      uint32_t start = HAL_GetTick();
      bool ok = step->run(details, sizeof(details));
      uint32_t duration = Board_ElapsedMs(start);
      size_t len;

      if (ok && (duration > step->timeout_ms))
      {
        ok = false;
        strncat(details, " timeout", sizeof(details) - strlen(details) - 1U);
      }
      /* Duration, so the station can watch the margins to the time limits */
      len = strlen(details);
      snprintf(&details[len], sizeof(details) - len, "%s[%lu ms]", (len > 0U) ? " " : "",
               (unsigned long)duration);
#ifdef APPSETUP_FORCE_FAIL
      /* Build with -DAPPSETUP_FORCE_FAIL=<n> to check the skip and fail paths. */
      if (step->number == APPSETUP_FORCE_FAIL)
      {
        ok = false;
        strncat(details, " forced", sizeof(details) - strlen(details) - 1U);
      }
#endif
      result = ok ? "PASS" : "FAIL";
      if (ok)
      {
        passed |= (uint16_t)(1U << step->number);
      }
      else
      {
        size_t used = strlen(failed);
        snprintf(&failed[used], sizeof(failed) - used, "%s%u", (used > 0U) ? "," : "",
                 step->number);
      }
    }

    Log("STEP %u %s%s%s", step->number, result, (details[0] != '\0') ? " " : "", details);
    /* The only watchdog refresh during the steps; each step's limit is below its period */
    HAL_IWDG_Refresh(&hiwdg);
  }

  identity = SetupSteps_Identity();
  if (identity != NULL)
  {
    char hex[HEX_SIZE(sizeof(identity->app_key))];

    LogChecked("DEVEUI %s %s",
               Hex_Format(identity->dev_eui, sizeof(identity->dev_eui), hex, sizeof(hex)),
               DeviceConfig_SourceText(identity->dev_eui_source));
    LogChecked("KEY %s",
               Hex_Format(identity->app_key, sizeof(identity->app_key), hex, sizeof(hex)));
  }

  tests_passed = (failed[0] == '\0');
  Log("RESULT %s%s%s", tests_passed ? "PASS" : "FAIL", tests_passed ? "" : " ", failed);
}

static void RunTests(void)
{
  uint8_t uid64[8];
  char hex[HEX_SIZE(sizeof(uid64))];

  /* UID64 as ST's LoRaWAN application reads it, which is also the DevEUI from UID64 */
  GetUniqueId(uid64);
  Log("SETUP %s UID64 %s TARGET %u%s", APPSETUP_VERSION,
      Hex_Format(uid64, sizeof(uid64), hex, sizeof(hex)), (unsigned)APPSETUP_TARGET_MM,
      BUILD_TEST_FIELD);

  if (watchdog_reset)
  {
    /* A step hung and the watchdog restarted the MCU: report it instead of running again. */
    tests_passed = false;
    Log("RESULT FAIL watchdog");
    return;
  }

  RunSteps();
}

/* Step 10: green 0.9 s and red 0.1 s on pass, steady red on fail. */
static void ShowResult(void)
{
  if (tests_passed)
  {
    bool green = (Board_TicksToMs(HAL_GetTick()) % LED_PASS_PERIOD_MS) < LED_PASS_GREEN_MS;
    Board_LedSet(!green, green);
  }
  else
  {
    Board_LedSet(true, false);
  }
}

void MX_LoRaWAN_Init(void)
{
  SystemApp_Init();

  watchdog_reset = (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) != 0U);
  __HAL_RCC_CLEAR_RESET_FLAGS();

  Board_LedSet(false, false);
}

/* main() runs the remaining peripheral initialisation, including I2C2, after MX_LoRaWAN_Init(),
 * so the steps run on the first call from the main loop. */
void MX_LoRaWAN_Process(void)
{
  if (!tests_done)
  {
    tests_done = true;
    RunTests();
  }

  ShowResult();
  HAL_IWDG_Refresh(&hiwdg);
}
