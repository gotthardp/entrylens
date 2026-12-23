/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32wlxx_hal.h"

#include "st25dvxxkc_conf.h"
/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);
void MX_DMA_Init(void);
void MX_RTC_Init(void);
void MX_SUBGHZ_Init(void);
void MX_USART2_UART_Init(void);
void MX_ADC_Init(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define RTC_N_PREDIV_S 10
#define RTC_PREDIV_S ((1<<RTC_N_PREDIV_S)-1)
#define RTC_PREDIV_A ((1<<(15-RTC_N_PREDIV_S))-1)
#define EN_TOF_Pin GPIO_PIN_5
#define EN_TOF_GPIO_Port GPIOB
#define TOF_SYNC_Pin GPIO_PIN_6
#define TOF_SYNC_GPIO_Port GPIOB
#define TOF_INT_Pin GPIO_PIN_7
#define TOF_INT_GPIO_Port GPIOB
#define TOF_INT_EXTI_IRQn EXTI9_5_IRQn
#define RF_SW_CTRL1_Pin GPIO_PIN_8
#define RF_SW_CTRL1_GPIO_Port GPIOB
#define STAT_LED_R_Pin GPIO_PIN_0
#define STAT_LED_R_GPIO_Port GPIOA
#define NFC_GPO_Pin GPIO_PIN_1
#define NFC_GPO_GPIO_Port GPIOA
#define NFC_GPO_EXTI_IRQn EXTI1_IRQn
#define SPI_CS_Pin GPIO_PIN_4
#define SPI_CS_GPIO_Port GPIOA
#define EN_1V8_Pin GPIO_PIN_8
#define EN_1V8_GPIO_Port GPIOA
#define STAT_LED_G_Pin GPIO_PIN_2
#define STAT_LED_G_GPIO_Port GPIOB
#define RF_SW_CTRL2_Pin GPIO_PIN_13
#define RF_SW_CTRL2_GPIO_Port GPIOC

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
