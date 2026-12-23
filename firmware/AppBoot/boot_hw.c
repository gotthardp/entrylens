// SPDX-License-Identifier: MPL-2.0
/**
 * The bootloader's hardware (boot_hw.h), set up as the CubeMX main.c and MSP do for the
 * peripherals it uses.
 */
#include "boot_hw.h"

#include <stdarg.h>

#include "custom_bus.h"
#include "main.h"
#include "reset_reg.h"

#define TICK_HZ       1024U   /* as the operational firmware's RTC ticks (board.h) */
#define LOG_BAUD      115200U /* USART2 clocked from SYSCLK, as in the CubeMX MSP */

IWDG_HandleTypeDef hiwdg;
SPI_HandleTypeDef hspi1;

static void (*gpo_callback)(void);

/* The HAL's time base: SysTick at TICK_HZ instead of 1 kHz */
HAL_StatusTypeDef HAL_InitTick(uint32_t TickPriority)
{
  if (SysTick_Config(SystemCoreClock / TICK_HZ) != 0U)
  {
    return HAL_ERROR;
  }
  HAL_NVIC_SetPriority(SysTick_IRQn, TickPriority, 0U);
  return HAL_OK;
}

void SysTick_Handler(void)
{
  HAL_IncTick();
}

/* Board_TicksToMs() converts with the timer server's function, which the bootloader does not
 * have; its SysTick ticks at the same 1024 Hz */
uint32_t TIMER_IF_Convert_Tick2ms(uint32_t tick)
{
  return (uint32_t)(((uint64_t)tick * 1000U) >> 10); /* / TICK_HZ */
}

void EXTI1_IRQHandler(void)
{
  __HAL_GPIO_EXTI_CLEAR_IT(NFC_GPO_Pin);
  gpo_callback();
}

static void Fail(void)
{
  /* Clock or peripheral set-up failed: the watchdog resets */
  for (;;)
  {
  }
}

static void ClockInit(void)
{
  RCC_OscInitTypeDef osc = { 0 };
  RCC_ClkInitTypeDef clk = { 0 };

  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
  osc.OscillatorType = RCC_OSCILLATORTYPE_MSI;
  osc.MSIState = RCC_MSI_ON;
  osc.MSICalibrationValue = RCC_MSICALIBRATION_DEFAULT;
  osc.MSIClockRange = RCC_MSIRANGE_11;
  osc.PLL.PLLState = RCC_PLL_NONE;
  clk.ClockType = RCC_CLOCKTYPE_HCLK3 | RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                  RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
  clk.SYSCLKSource = RCC_SYSCLKSOURCE_MSI;
  clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
  clk.APB1CLKDivider = RCC_HCLK_DIV1;
  clk.APB2CLKDivider = RCC_HCLK_DIV1;
  clk.AHBCLK3Divider = RCC_SYSCLK_DIV1;
  if ((HAL_RCC_OscConfig(&osc) != HAL_OK) || (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2) != HAL_OK))
  {
    Fail();
  }
}

static void GpioInit(void)
{
  GPIO_InitTypeDef pin = { 0 };

  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();

  /* Sensor rails and LED off, NOR deselected, RF switch off */
  HAL_GPIO_WritePin(GPIOB, EN_TOF_Pin | TOF_SYNC_Pin | RF_SW_CTRL1_Pin | STAT_LED_G_Pin,
                    GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOA, STAT_LED_R_Pin | EN_1V8_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(SPI_CS_GPIO_Port, SPI_CS_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(RF_SW_CTRL2_GPIO_Port, RF_SW_CTRL2_Pin, GPIO_PIN_RESET);
  pin.Mode = GPIO_MODE_OUTPUT_PP;
  pin.Pull = GPIO_NOPULL;
  pin.Speed = GPIO_SPEED_FREQ_LOW;
  pin.Pin = EN_TOF_Pin | TOF_SYNC_Pin | RF_SW_CTRL1_Pin | STAT_LED_G_Pin;
  HAL_GPIO_Init(GPIOB, &pin);
  pin.Pin = STAT_LED_R_Pin | SPI_CS_Pin | EN_1V8_Pin;
  HAL_GPIO_Init(GPIOA, &pin);
  pin.Pin = RF_SW_CTRL2_Pin;
  HAL_GPIO_Init(RF_SW_CTRL2_GPIO_Port, &pin);

  /* The tag's GPO: open drain, pulled up, pulses low */
  pin.Pin = NFC_GPO_Pin;
  pin.Mode = GPIO_MODE_IT_FALLING;
  HAL_GPIO_Init(NFC_GPO_GPIO_Port, &pin);
  HAL_NVIC_SetPriority(NFC_GPO_EXTI_IRQn, 0U, 0U);
  HAL_NVIC_EnableIRQ(NFC_GPO_EXTI_IRQn);
}

/* As MX_IWDG_Init(): LSI / 256, reload 4095, about 32 s */
static void WatchdogInit(void)
{
  hiwdg.Instance = IWDG;
  hiwdg.Init.Prescaler = IWDG_PRESCALER_256;
  hiwdg.Init.Window = 4095U;
  hiwdg.Init.Reload = 4095U;
  if (HAL_IWDG_Init(&hiwdg) != HAL_OK)
  {
    Fail();
  }
#if defined(DEBUG)
  __HAL_DBGMCU_FREEZE_IWDG();
#endif
}

void HAL_SPI_MspInit(SPI_HandleTypeDef *hspi)
{
  GPIO_InitTypeDef pin = { 0 };

  (void)hspi;
  __HAL_RCC_SPI1_CLK_ENABLE();
  pin.Pin = GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7; /* SCK, MISO, MOSI */
  pin.Mode = GPIO_MODE_AF_PP;
  pin.Pull = GPIO_NOPULL;
  pin.Speed = GPIO_SPEED_FREQ_LOW;
  pin.Alternate = GPIO_AF5_SPI1;
  HAL_GPIO_Init(GPIOA, &pin);
}

/* As MX_SPI1_Init() */
static void SpiInit(void)
{
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_2;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 7U;
  hspi1.Init.CRCLength = SPI_CRC_LENGTH_DATASIZE;
  hspi1.Init.NSSPMode = SPI_NSS_PULSE_ENABLE;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Fail();
  }
}

/* USART2 transmit only, polled: PA2, 115200 8N1 */
static void UartInit(void)
{
  GPIO_InitTypeDef pin = { 0 };

  __HAL_RCC_USART2_CONFIG(RCC_USART2CLKSOURCE_SYSCLK);
  __HAL_RCC_USART2_CLK_ENABLE();
  pin.Pin = GPIO_PIN_2;
  pin.Mode = GPIO_MODE_AF_PP;
  pin.Pull = GPIO_NOPULL;
  pin.Speed = GPIO_SPEED_FREQ_LOW;
  pin.Alternate = GPIO_AF7_USART2;
  HAL_GPIO_Init(GPIOA, &pin);
  USART2->BRR = (HAL_RCC_GetSysClockFreq() + (LOG_BAUD / 2U)) / LOG_BAUD;
  USART2->CR1 = USART_CR1_TE | USART_CR1_UE;
}

static void Put(const char *text)
{
  while (*text != '\0')
  {
    while ((USART2->ISR & USART_ISR_TXE_TXFNF) == 0U)
    {
    }
    USART2->TDR = (uint8_t)*text++;
  }
}

void BootHw_Log(const char *first, ...)
{
  va_list args;

  Put("BOOT ");
  va_start(args, first);
  for (const char *part = first; part != NULL; part = va_arg(args, const char *))
  {
    Put(part);
  }
  va_end(args);
  Put("\r\n");
}

void BootHw_LogNumber(const char *text, uint32_t n)
{
  char digits[11];
  size_t i = sizeof(digits) - 1U;

  digits[i] = '\0';
  do
  {
    digits[--i] = (char)('0' + (n % 10U));
    n /= 10U;
  } while (n != 0U);
  BootHw_Log(text, &digits[i], NULL);
}

void BootHw_Init(void (*on_gpo)(void))
{
  gpo_callback = on_gpo;
  (void)HAL_Init();
  WatchdogInit(); /* first (Section 3.1 step 1), so a failing set-up below ends in a reset */
  ClockInit();
  GpioInit();
  UartInit();
  SpiInit();
  (void)BSP_I2C2_Init();
  /* The backup registers: their APB clock, and write access */
  __HAL_RCC_RTCAPB_CLK_ENABLE();
  HAL_PWR_EnableBkUpAccess();
}

void BootHw_Refresh(void)
{
  (void)HAL_IWDG_Refresh(&hiwdg);
}

uint32_t BootHw_ResetRegRead(void)
{
  return (&TAMP->BKP0R)[RESET_REG];
}

void BootHw_ResetRegWrite(uint32_t value)
{
  (&TAMP->BKP0R)[RESET_REG] = value;
}

void BootHw_Jump(uint32_t vectors)
{
  uint32_t sp = ((const uint32_t *)vectors)[0];
  uint32_t reset = ((const uint32_t *)vectors)[1];

  /* The last log byte out */
  while ((USART2->ISR & USART_ISR_TC) == 0U)
  {
  }
  __disable_irq();
  /* HAL_RCC_DeInit() restarts the SysTick for the reset clock, so it is stopped afterwards */
  (void)HAL_RCC_DeInit();
  (void)HAL_DeInit(); /* resets the peripherals; the RTC, its backup registers and the IWDG stay */
  SysTick->CTRL = 0U;
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
  for (uint32_t i = 0U; i < (sizeof(NVIC->ICER) / sizeof(NVIC->ICER[0])); i++)
  {
    NVIC->ICER[i] = 0xFFFFFFFFUL;
    NVIC->ICPR[i] = 0xFFFFFFFFUL;
  }
  __HAL_GPIO_EXTI_CLEAR_IT(NFC_GPO_Pin);
  SCB->VTOR = vectors;
  __DSB();
  __ISB();
  __set_MSP(sp);
  __enable_irq();
  ((void (*)(void))reset)();
  for (;;)
  {
  }
}
