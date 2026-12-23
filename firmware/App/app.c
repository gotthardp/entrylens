// SPDX-License-Identifier: MPL-2.0
/**
 * Operational firmware (DESIGN.md Section 4).
 *
 * main() calls App_Init() after the peripherals, just before the LoRaWAN stack starts, so the
 * start-up (Section 4.1) reads the device configuration record first: the stack then joins with
 * its DevEUI and AppKey, and a device that stops at start-up never transmits.
 *
 * The MCU never enters Stop mode (LOW_POWER_DISABLE), so the main loop runs continuously and
 * refreshes the watchdog on every pass. Fatal errors (Error_Handler, HardFault) loop without
 * refreshing it, so they end in a watchdog reset.
 */
#include "app.h"

#include <stdbool.h>
#include <string.h>

#include "board.h"
#include "dev_stats.h"
#include "device_config.h"
#include "faults.h"
#include "fw_update.h"
#include "fw_version.h"
#include "hex.h"
#include "led.h"
#include "lorawan_conf.h"
#include "main.h"
#include "nfc_check.h"
#include "nor_flash.h"
#include "reset_guard.h"
#include "sensor.h"
#include "sys_app.h"
#include "uplink.h"

/* The stack would print the AppKey from the record to the UART log at every start-up. */
#if KEY_EXTRACTABLE != 0
#error "Set LoRaWAN commissioning > Enable Key read access (KEY_EXTRACTABLE) to false in CubeMX"
#endif

#ifdef APP_DEVELOPMENT
#define BUILD_NOTE " (development build)"
#else
#define BUILD_NOTE ""
#endif

#ifdef APP_INJECT_HANG
#define HANG_AFTER_MS      3000U
#endif

extern IWDG_HandleTypeDef hiwdg;

static bool config_valid;
static DeviceConfig_t config;
#ifdef APP_INJECT_HANG
static uint32_t start_tick; /* HAL_GetTick() follows the RTC, which runs on across resets */
#endif

/* Stops for good, until a reset or power-off: radio and sensor off, LED steady red. The LoRaWAN
 * stack never runs again, so the radio stays idle. */
static void Halt(const char *reason)
{
  Board_SensorRailsOff();
  Led_Stop();
  APP_LOG(TS_ON, VLEVEL_M, "STOPPED: %s\r\n", reason);
  for (;;)
  {
    HAL_IWDG_Refresh(&hiwdg);
  }
}

static bool ReadConfig(void)
{
  NorRecordStatus_t status = NOR_RECORD_IO_ERROR;
  char eui[HEX_SIZE(sizeof(config.dev_eui))];

  if (Nor_Init() == NOR_STATUS_OK)
  {
    status = DeviceConfig_Read(&config);
  }
#ifdef APP_INJECT_NO_CONFIG
  status = NOR_RECORD_INVALID;
#endif
  if (status != NOR_RECORD_OK)
  {
    APP_LOG(TS_ON, VLEVEL_M, "Device configuration record: %s\r\n",
            NorRecord_StatusText(status));
    return false;
  }
  APP_LOG(TS_ON, VLEVEL_M, "DevEUI %s (%s)\r\n",
          Hex_Format(config.dev_eui, sizeof(config.dev_eui), eui, sizeof(eui)),
          DeviceConfig_SourceText(config.dev_eui_source));
  return true;
}

/* DESIGN.md Section 4.1, steps 1 and 2 */
static void Start(void)
{
  ResetGuard_Start();

#ifdef APP_INJECT_HANG
  start_tick = HAL_GetTick();
#endif
  APP_LOG(TS_ON, VLEVEL_M, "Reset by %s, fast watchdog resets in a row: %u\r\n",
          ResetGuard_WasWatchdog() ? "watchdog" : "another cause",
          (unsigned)ResetGuard_FastCount());

  Board_SensorReset();

  if (!ReadConfig())
  {
    Halt("no valid device configuration record");
  }
  config_valid = true;

  Led_Start();
  NfcCheck_Init();
  /* Step 4: the firmware record goes before this, as the tag refuses user memory
   * writes while the mailbox is enabled */
  FwUpdate_Init(config.dev_eui);
  Uplink_Init();
}

void App_Init(void)
{
  DevStats_Init();
  ResetGuard_ReadCause();
  Board_LedSet(false, false);
#ifdef APP_INJECT
  APP_LOG(TS_OFF, VLEVEL_M, "\r\nEntrylens %s%s (test build: inject %s)\r\n", FW_VERSION,
          BUILD_NOTE, APP_INJECT);
#else
  APP_LOG(TS_OFF, VLEVEL_M, "\r\nEntrylens %s%s\r\n", FW_VERSION, BUILD_NOTE);
#endif
  Start();
}

bool App_GetDevEui(uint8_t *dev_eui)
{
  if (!config_valid)
  {
    return false;
  }
  memcpy(dev_eui, config.dev_eui, sizeof(config.dev_eui));
  return true;
}

bool App_GetAppKey(uint8_t *app_key)
{
  if (!config_valid)
  {
    return false;
  }
  memcpy(app_key, config.app_key, sizeof(config.app_key));
  return true;
}

void App_Process(void)
{
  /* Refreshed from the main loop, not from an interrupt, so a hung main loop still lets the
   * watchdog expire. */
  HAL_IWDG_Refresh(&hiwdg);

  Led_SetJoined(Uplink_Joined());
  FwUpdate_Process();
  /* During a transfer ranging is paused, and the NFC check ends without touching the tag, so the
   * uplinks go on. */
  if (FwUpdate_Active())
  {
    NfcCheck_Cancel();
  }
  else
  {
    Sensor_Process();
    NfcCheck_Process();
  }
  Uplink_Process();

#ifdef APP_INJECT_HANG
  if (Board_ElapsedMs(start_tick) > HANG_AFTER_MS)
  {
    APP_LOG(TS_ON, VLEVEL_M, "Injected hang\r\n");
    for (;;)
    {
    }
  }
#endif
}
