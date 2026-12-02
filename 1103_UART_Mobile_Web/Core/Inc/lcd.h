/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    lcd.h
  * @brief   ILI9341 LCD driver over FSMC NE4 (A6 register select), landscape 320x240.
  *          Coordinate origin is top-left; x right, y down.
  *          LCD_Fill end coordinate is EXCLUSIVE (matches course driver).
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __LCD_H
#define __LCD_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* RGB565 colors */
#define LCD_COLOR_WHITE  0xFFFFU
#define LCD_COLOR_BLACK  0x0000U
#define LCD_COLOR_BLUE   0x001FU
#define LCD_COLOR_RED    0xF800U
#define LCD_COLOR_GREEN  0x07E0U
#define LCD_COLOR_YELLOW 0xFFE0U

/* Font sizes (pixel height classes) */
#define FONT16 16U
#define FONT24 24U
#define FONT32 32U

extern uint16_t lcddev_width;
extern uint16_t lcddev_height;

void LCD_Init(void);
void LCD_Clear(uint16_t color);
void LCD_Fill(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t color);
void LCD_DrawChar(uint16_t x, uint16_t y, char ch, uint8_t size, uint16_t fg, uint16_t bg);
void LCD_ShowString(uint16_t x, uint16_t y, const char *str, uint8_t size, uint16_t fg, uint16_t bg);
uint16_t LCD_StringWidth(const char *str, uint8_t size);
void LCD_ShowStringCenter(uint16_t y, const char *str, uint8_t size,
                          uint16_t fg, uint16_t bg, uint16_t bandColor);

#ifdef __cplusplus
}
#endif

#endif /* __LCD_H */
