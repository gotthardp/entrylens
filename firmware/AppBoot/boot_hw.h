// SPDX-License-Identifier: MPL-2.0
/**
 * The bootloader's hardware (DESIGN.md Section 3): its own minimal start-up instead of the
 * CubeMX main.c, whose RTC timer server, trace, ADC, RNG and radio would not fit 40 KB.
 */
#ifndef BOOT_HW_H
#define BOOT_HW_H

#include <stdbool.h>
#include <stdint.h>

/* HAL, 48 MHz from the MSI, GPIO (sensor rails off), the IWDG with the operational firmware's
 * period, SPI1 (NOR), I2C2 (tag), the UART log and the tag's GPO interrupt, which calls on_gpo.
 * HAL_GetTick() counts 1024 ticks a second, as the RTC ticks of the operational firmware do, for
 * Board_ElapsedMs(). */
void BootHw_Init(void (*on_gpo)(void));

void BootHw_Refresh(void);

/* Logs "BOOT " and the parts, then a line end; a NULL ends the list. Waits until sent. */
void BootHw_Log(const char *first, ...);

/* Logs "BOOT ", text and n in decimal */
void BootHw_LogNumber(const char *text, uint32_t n);

/* The fast-reset register (reset_reg.h), an RTC backup register */
uint32_t BootHw_ResetRegRead(void);
void BootHw_ResetRegWrite(uint32_t value);

/* Starts the operational firmware from the vector table at vectors: resets the peripherals and
 * the clocks it set up, keeps the RTC and the IWDG. Does not return. */
void BootHw_Jump(uint32_t vectors);

#endif /* BOOT_HW_H */
