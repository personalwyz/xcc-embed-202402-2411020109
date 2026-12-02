/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    seg.h
  * @brief   6-digit LED scan driver on FSMC NE3 (0x68000000), driven by TIM7 @1kHz.
  ******************************************************************************
  */
/* USER CODE END Header */
#ifndef __SEG_H
#define __SEG_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

void SEG_SetTime(uint8_t hour, uint8_t min, uint8_t sec);
void SEG_ScanOne(void);

#ifdef __cplusplus
}
#endif
#endif /* __SEG_H */
