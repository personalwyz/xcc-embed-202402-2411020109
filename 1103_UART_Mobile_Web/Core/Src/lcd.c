/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    lcd.c
  * @brief   ILI9341 LCD driver (FSMC NE4, A6 RS), portrait init then landscape.
  *          Adapted from the verified Chapter "DSGLCD-Lab" panel_init sequence.
  ******************************************************************************
  */
/* USER CODE END Header */

#include "lcd.h"
#include "lcdfont.h"

/* FSMC NE4: command at A6=0, data at A6=1 (16-bit bus -> byte offset 0x80) */
#define LCD_COMMAND_REG (*(volatile uint16_t *)0x6C00007EUL)
#define LCD_DATA_REG    (*(volatile uint16_t *)0x6C000080UL)

uint16_t lcddev_width = 320;
uint16_t lcddev_height = 240;

static void LCD_WR_REG(uint16_t cmd) { LCD_COMMAND_REG = cmd; }
static void LCD_WR_DATA(uint16_t dat) { LCD_DATA_REG = dat; }

static void LCD_OpenWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
  LCD_WR_REG(0x2A);
  LCD_WR_DATA(x0 >> 8); LCD_WR_DATA(x0 & 0xFF);
  LCD_WR_DATA(x1 >> 8); LCD_WR_DATA(x1 & 0xFF);
  LCD_WR_REG(0x2B);
  LCD_WR_DATA(y0 >> 8); LCD_WR_DATA(y0 & 0xFF);
  LCD_WR_DATA(y1 >> 8); LCD_WR_DATA(y1 & 0xFF);
  LCD_WR_REG(0x2C);
}

static void LCD_WriteCmdParams(uint8_t cmd, const uint8_t *params, uint16_t len)
{
  uint16_t i;
  LCD_WR_REG(cmd);
  for (i = 0; i < len; i++) LCD_WR_DATA(params[i]);
}

static void LCD_PanelInit(void)
{
  static const uint8_t p1[]  = {0x00,0xC1,0x30};
  static const uint8_t p2[]  = {0x64,0x03,0x12,0x81};
  static const uint8_t p3[]  = {0x85,0x10,0x7A};
  static const uint8_t p4[]  = {0x39,0x2C,0x00,0x34,0x02};
  static const uint8_t p5[]  = {0x20};
  static const uint8_t p6[]  = {0x00,0x00};
  static const uint8_t p7[]  = {0x1B};
  static const uint8_t p8[]  = {0x01};
  static const uint8_t p9[]  = {0x30,0x30};
  static const uint8_t p10[] = {0xB7};
  static const uint8_t p11[] = {0x68}; /* MADCTL: landscape 320x240, BGR */
  static const uint8_t p12[] = {0x55};
  static const uint8_t p13[] = {0x00,0x1A};
  static const uint8_t p14[] = {0x0A,0xA2};
  static const uint8_t p15[] = {0x00};
  static const uint8_t p16[] = {0x01};
  static const uint8_t p17[] = {0x0F,0x2A,0x28,0x08,0x0E,0x08,0x54,0xA9,0x43,0x0A,0x0F,0x00,0x00,0x00,0x00};
  static const uint8_t p18[] = {0x00,0x15,0x17,0x07,0x11,0x06,0x2B,0x56,0x3C,0x05,0x10,0x0F,0x3F,0x3F,0x0F};

  HAL_Delay(50);
  LCD_WriteCmdParams(0xCF, p1, 3);
  LCD_WriteCmdParams(0xED, p2, 4);
  LCD_WriteCmdParams(0xE8, p3, 3);
  LCD_WriteCmdParams(0xCB, p4, 5);
  LCD_WriteCmdParams(0xF7, p5, 1);
  LCD_WriteCmdParams(0xEA, p6, 2);
  LCD_WriteCmdParams(0xC0, p7, 1);
  LCD_WriteCmdParams(0xC1, p8, 1);
  LCD_WriteCmdParams(0xC5, p9, 2);
  LCD_WriteCmdParams(0xC7, p10, 1);
  LCD_WriteCmdParams(0x36, p11, 1);
  LCD_WriteCmdParams(0x3A, p12, 1);
  LCD_WriteCmdParams(0xB1, p13, 2);
  LCD_WriteCmdParams(0xB6, p14, 2);
  LCD_WriteCmdParams(0xF2, p15, 1);
  LCD_WriteCmdParams(0x26, p16, 1);
  LCD_WriteCmdParams(0xE0, p17, 15);
  LCD_WriteCmdParams(0xE1, p18, 15);
  LCD_WR_REG(0x11);
  HAL_Delay(120);
  LCD_WR_REG(0x29);
}

void LCD_Init(void)
{
  LCD_PanelInit();
  lcddev_width = 320;
  lcddev_height = 240;
}

void LCD_Clear(uint16_t color)
{
  LCD_Fill(0, 0, lcddev_width, lcddev_height, color);
}

/* End coordinate is EXCLUSIVE, matching the course driver semantics. */
void LCD_Fill(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t color)
{
  uint32_t i, total;
  if (x1 <= x0 || y1 <= y0) return;
  LCD_OpenWindow(x0, y0, (uint16_t)(x1 - 1), (uint16_t)(y1 - 1));
  total = (uint32_t)(x1 - x0) * (uint32_t)(y1 - y0);
  for (i = 0; i < total; i++) LCD_DATA_REG = color;
}

/* Draw one glyph. size in {16,24,32}; scale=size/8. Cell width = 5*scale+1. */
void LCD_DrawChar(uint16_t x, uint16_t y, char ch, uint8_t size, uint16_t fg, uint16_t bg)
{
  uint8_t scale = (uint8_t)(size / 8U);
  uint8_t idx, col, row, vr;
  uint16_t cw = (uint16_t)(5U * scale + 1U);
  uint16_t ch_h = (uint16_t)(7U * scale);
  const uint8_t *glyph;

  if (scale == 0U) scale = 1U;
  if ((uint8_t)ch < 0x20U || (uint8_t)ch > 0x7EU) ch = ' ';
  idx = (uint8_t)(ch - 0x20U);
  glyph = LCD_Font5x7[idx];

  /* paint background cell first so shortened strings leave no old pixels */
  LCD_Fill(x, y, (uint16_t)(x + cw), (uint16_t)(y + ch_h + scale), bg);

  /* ILI9341 GRAM autoincrements in raster order: an entire row left-to-right,
     then the next row. The font is column-major (glyph[col] bit0 = top row),
     so emit pixels as: font row -> vertical repeat -> font column ->
     horizontal repeat. The old order (row, col, v_repeat, h_repeat) pushed
     scale*scale pixels per font column, wrapping mid-glyph and smearing text;
     the larger the scale the worse it looked. */
  LCD_OpenWindow(x, y, (uint16_t)(x + 5U * scale - 1U), (uint16_t)(y + ch_h - 1U));
  for (row = 0; row < 7U; row++)
  {
    for (vr = 0; vr < scale; vr++)
    {
      for (col = 0; col < 5U; col++)
      {
        uint8_t on = (glyph[col] >> row) & 0x01U;
        uint16_t px;
        for (px = 0; px < scale; px++)
        {
          LCD_DATA_REG = on ? fg : bg;
        }
      }
    }
  }
}

uint16_t LCD_StringWidth(const char *str, uint8_t size)
{
  uint8_t scale = (uint8_t)(size / 8U);
  uint16_t n = 0;
  if (scale == 0U) scale = 1U;
  while (*str) { n++; str++; }
  return (uint16_t)(n * (5U * scale + 1U));
}

void LCD_ShowString(uint16_t x, uint16_t y, const char *str, uint8_t size, uint16_t fg, uint16_t bg)
{
  uint8_t scale = (uint8_t)(size / 8U);
  uint16_t step;
  if (scale == 0U) scale = 1U;
  step = (uint16_t)(5U * scale + 1U);
  while (*str)
  {
    LCD_DrawChar(x, y, *str, size, fg, bg);
    x = (uint16_t)(x + step);
    str++;
  }
}

/* Clear a full band then draw the string centered horizontally. */
void LCD_ShowStringCenter(uint16_t y, const char *str, uint8_t size,
                          uint16_t fg, uint16_t bg, uint16_t bandColor)
{
  uint16_t w = LCD_StringWidth(str, size);
  uint16_t x;
  LCD_Fill(0, y, lcddev_width, (uint16_t)(y + size), bandColor);
  x = (w < lcddev_width) ? (uint16_t)((lcddev_width - w) / 2U) : 0U;
  LCD_ShowString(x, y, str, size, fg, bg);
}
