/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    app.h
  * @brief   Application: 7-byte UART queue/protocol, software clock, LCD refresh.
  ******************************************************************************
  */
/* USER CODE END Header */
#ifndef __APP_H
#define __APP_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* Observability counters (watch these in a debug session) */
extern volatile uint32_t uart_bytes;
extern volatile uint32_t uart_frames;
extern volatile uint32_t uart_rejects;
extern volatile uint32_t uart_errors;
extern volatile uint32_t uart_overflows;

void App_Init(void);
void App_RxIRQ(uint8_t byte);      /* ISR: enqueue only */
void App_UartError(void);          /* ISR: count UART error + resubscribe */
void App_Task(void);               /* main loop: one byte per call + tasks */
void App_Tick1s(void);             /* TIM6 period elapsed: advance clock */

#ifdef __cplusplus
}
#endif
#endif /* __APP_H */
