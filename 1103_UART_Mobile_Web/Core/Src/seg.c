/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    seg.c
  * @brief   6-digit LED scan (common-cathode, active low segment & position).
  *          Called once per TIM7 period; each call lights exactly one position.
  ******************************************************************************
  */
/* USER CODE END Header */

#include "seg.h"

#define SEG_ADDR 0x68000000UL
#define PORT16(addr) (*(volatile uint16_t *)(addr))

/* 0..9, blank(10). Bit pattern is active-low for common-cathode modules. */
static const uint8_t seg_code[11] = {
  0xC0, 0xF9, 0xA4, 0xB0, 0x99, 0x92, 0x82, 0xF8, 0x80, 0x90, 0xFF
};
static const uint8_t pos_code[6] = { 0xFE, 0xFD, 0xFB, 0xF7, 0xEF, 0xDF };

static volatile uint8_t digits[6] = {0, 0, 0, 0, 0, 0};
static uint8_t scan_pos = 0;

void SEG_SetTime(uint8_t hour, uint8_t min, uint8_t sec)
{
  digits[0] = (uint8_t)(hour / 10U);
  digits[1] = (uint8_t)(hour % 10U);
  digits[2] = (uint8_t)(min / 10U);
  digits[3] = (uint8_t)(min % 10U);
  digits[4] = (uint8_t)(sec / 10U);
  digits[5] = (uint8_t)(sec % 10U);
}

void SEG_ScanOne(void)
{
  uint8_t d = digits[scan_pos];
  if (d > 10U) d = 10U;
  PORT16(SEG_ADDR) = (uint16_t)(((uint16_t)pos_code[scan_pos] << 8) | seg_code[d]);
  scan_pos++;
  if (scan_pos >= 6U) scan_pos = 0U;
}
