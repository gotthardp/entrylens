// SPDX-License-Identifier: MPL-2.0
/**
 * Board functions shared by the setup and operational firmware.
 */
#include "board.h"

#include "main.h"
#include "timer_if.h"

uint32_t Board_TicksToMs(uint32_t ticks)
{
  return TIMER_IF_Convert_Tick2ms(ticks);
}

uint32_t Board_ElapsedMs(uint32_t since)
{
  return Board_TicksToMs(HAL_GetTick() - since);
}

void Board_LedSet(bool red, bool green)
{
  HAL_GPIO_WritePin(STAT_LED_R_GPIO_Port, STAT_LED_R_Pin, red ? GPIO_PIN_SET : GPIO_PIN_RESET);
  HAL_GPIO_WritePin(STAT_LED_G_GPIO_Port, STAT_LED_G_Pin, green ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* +1V8 must never be on without +3V3_TOF: the sensor then holds SDA low, and the LSF0204 passes
 * that to the whole I2C2 bus, NFC tag included (hardware DESIGN.md 4.6). */
void Board_SensorRailsOn(void)
{
  HAL_GPIO_WritePin(EN_TOF_GPIO_Port, EN_TOF_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(EN_1V8_GPIO_Port, EN_1V8_Pin, GPIO_PIN_SET);
}

void Board_SensorRailsOff(void)
{
  HAL_GPIO_WritePin(EN_1V8_GPIO_Port, EN_1V8_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(EN_TOF_GPIO_Port, EN_TOF_Pin, GPIO_PIN_RESET);
}

void Board_SensorReset(void)
{
  Board_SensorRailsOff();
  HAL_Delay(BOARD_RAILS_SETTLE_MS);
  Board_SensorRailsOn();
}

/* +5V divider R8/R9, both 10 kOhm: the ADC sees half of +5V */
#define V5_DIVIDER_RATIO 2U
#define ADC_CHANNEL_5V   ADC_CHANNEL_6 /* PA10, 5V_MONITOR */
#define ADC_SAMPLES      16U

extern ADC_HandleTypeDef hadc;

/* Averages ADC_SAMPLES conversions of channel; returns 0 on error. */
static uint32_t AdcRead(uint32_t channel)
{
  ADC_ChannelConfTypeDef config = { 0 };
  uint32_t sum = 0U;

  config.Channel = channel;
  config.Rank = ADC_REGULAR_RANK_1;
  config.SamplingTime = ADC_SAMPLINGTIME_COMMON_2;
  if (HAL_ADC_ConfigChannel(&hadc, &config) != HAL_OK)
  {
    return 0U;
  }
  for (uint32_t i = 0U; i < ADC_SAMPLES; i++)
  {
    if ((HAL_ADC_Start(&hadc) != HAL_OK) || (HAL_ADC_PollForConversion(&hadc, 10U) != HAL_OK))
    {
      (void)HAL_ADC_Stop(&hadc);
      return 0U;
    }
    sum += HAL_ADC_GetValue(&hadc);
  }
  (void)HAL_ADC_Stop(&hadc);
  return sum / ADC_SAMPLES;
}

bool Board_Read5V(uint32_t *v5_mv, uint32_t *vdda_mv)
{
  uint32_t vrefint_raw;
  uint32_t v5_raw;
  uint32_t vdda;

  /* Initialised for each measurement and released afterwards, as in ST's adc_if.c, which the
   * LoRaWAN stack uses for its battery level and which leaves the ADC de-initialised. */
  MX_ADC_Init();
  if (HAL_ADCEx_Calibration_Start(&hadc) != HAL_OK)
  {
    HAL_ADC_DeInit(&hadc);
    return false;
  }
  /* The internal reference needs at least 4 us of sampling (STM32WLE5 datasheet); the CubeMX
   * setting of 1.5 cycles is far too short, so the second common sampling time is used. */
  LL_ADC_SetSamplingTimeCommonChannels(hadc.Instance, LL_ADC_SAMPLINGTIME_COMMON_2,
                                       LL_ADC_SAMPLINGTIME_160CYCLES_5);

  vrefint_raw = AdcRead(ADC_CHANNEL_VREFINT);
  v5_raw = AdcRead(ADC_CHANNEL_5V);
  HAL_ADC_DeInit(&hadc);
  if (vrefint_raw == 0U)
  {
    return false;
  }

  vdda = __LL_ADC_CALC_VREFANALOG_VOLTAGE(vrefint_raw, LL_ADC_RESOLUTION_12B);
  *v5_mv = V5_DIVIDER_RATIO * __LL_ADC_CALC_DATA_TO_VOLTAGE(vdda, v5_raw, LL_ADC_RESOLUTION_12B);
  if (vdda_mv != NULL)
  {
    *vdda_mv = vdda;
  }
  return true;
}
