/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    lcdfont.h
  * @brief   5x7 ASCII font, column-major. Each glyph = 5 bytes, bit0 = top row.
  *          ASCII 0x20..0x7E. Scaled by integer factor to 16/24/32 px height.
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __LCDFONT_H
#define __LCDFONT_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* 95 printable glyphs, 5 columns each (bit0 = top pixel). */
extern const uint8_t LCD_Font5x7[95][5];

#ifdef __cplusplus
}
#endif

#endif /* __LCDFONT_H */
