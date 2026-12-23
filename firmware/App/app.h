// SPDX-License-Identifier: MPL-2.0
/**
 * Entrylens application entry points.
 *
 * This folder is not managed by STM32CubeMX. The generated code calls in here
 * from USER CODE hooks in LoRaWAN/App/app_lorawan.c, LoRaWAN/App/lora_app.c and
 * Core/Src/sys_app.c in cubemx/.
 */
#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>

/** Called once at startup, after the peripherals and the system services (timer server, trace)
 * are initialised and before the LoRaWAN stack starts. Runs the start-up (DESIGN.md Section 4.1)
 * and returns only with a valid device configuration record. */
void App_Init(void);

/** Called on every pass of the main loop, i.e. after every wake-up. */
void App_Process(void);

/** Credentials from the device configuration record, for the LoRaWAN stack. Return false before
 * App_Init() has read the record. */
bool App_GetDevEui(uint8_t *dev_eui);  /* 8 bytes */
bool App_GetAppKey(uint8_t *app_key);  /* 16 bytes */

#endif /* APP_H */
