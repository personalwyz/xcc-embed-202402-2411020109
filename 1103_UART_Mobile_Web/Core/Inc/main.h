/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file. Common defines of the application.
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32f4xx_hal.h"

/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* USER CODE BEGIN EM */

/* USER CODE END EM */

void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* USER CODE BEGIN Private defines */

/* 板载按键 PE0/PE1/PE2：调时/分/秒，上拉、下降沿 */
#define KEY_HOUR_Pin       GPIO_PIN_0
#define KEY_HOUR_GPIO_Port GPIOE
#define KEY_MIN_Pin        GPIO_PIN_1
#define KEY_MIN_GPIO_Port  GPIOE
#define KEY_SEC_Pin        GPIO_PIN_2
#define KEY_SEC_GPIO_Port  GPIOE

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
