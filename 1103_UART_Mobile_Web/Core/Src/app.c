/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    app.c
  * @brief   Application layer.
  *          ISR only enqueues bytes and immediately re-subscribes reception;
  *          the main loop dequeues ONE byte per call, builds the 7-byte packet,
  *          validates it and commits atomically, then refreshes LCD/DHT11/keys.
  ******************************************************************************
  */
/* USER CODE END Header */

#include "app.h"
#include "usart.h"
#include "tim.h"
#include "lcd.h"
#include "seg.h"
#include "dht11.h"

/* ---------------- queue (128 bytes, one slot reserved -> capacity 127) ------ */
#define RXQ_SIZE 128U
static volatile uint8_t rxq[RXQ_SIZE];
static volatile uint16_t rxq_head = 0U;
static volatile uint16_t rxq_tail = 0U;

volatile uint32_t uart_bytes = 0U;    /* bytes dequeued & acknowledged */
volatile uint32_t uart_frames = 0U;   /* legal 7-byte packets committed */
volatile uint32_t uart_rejects = 0U;  /* complete but illegal packets */
volatile uint32_t uart_errors = 0U;   /* HAL UART error callbacks */
volatile uint32_t uart_overflows = 0U;/* queue full events */

/* ---------------- clock state ---------------------------------------------- */
typedef struct {
  uint8_t year;   /* 00..99 -> 2000..2099 */
  uint8_t month;  /* 1..12 */
  uint8_t day;    /* 1..31 */
  uint8_t week;   /* 1..7  (Mon..Sun) */
  uint8_t hour;   /* 0..23 */
  uint8_t minute; /* 0..59 */
  uint8_t second; /* 0..59 */
} DateTime;

static volatile DateTime now = { 26U, 11U, 28U, 6U, 9U, 41U, 33U };
static volatile uint8_t ack = 0U;
static uint8_t packet[7];
static uint8_t pos = 0U;

static const char *WeekName[7] = {
  "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"
};

/* display cache */
static uint8_t last_hour = 0xFFU, last_min = 0xFFU, last_sec = 0xFFU;
static uint8_t last_date_key = 0xFFU;
static char last_status[24] = "";

/* uplink edge detection: send ENV/ERR only when a counter advances */
static uint32_t last_successes = 0U;
static uint32_t last_failures = 0U;

/* debug-pause detection: a large HAL_GetTick jump means CPU was halted */
static uint32_t last_tick = 0U;
static uint32_t debug_pause_at = 0U;

/* ---------------- tiny string helpers (avoid heavyweight stdio/string) ------ */
static char *UDec2(char *p, uint16_t v)   /* 2-digit zero-padded */
{
  p[0] = (char)('0' + (v / 10U) % 10U);
  p[1] = (char)('0' + (v % 10U));
  return p + 2;
}
static char *SPut(char *p, const char *s) { while (*s) *p++ = *s++; return p; }

/* unsigned decimal without zero padding (ACK counter / ENV seq / ERR code) */
static char *UDec(char *p, uint16_t v)
{
  char tmp[5];
  uint8_t n = 0U;
  if (v == 0U) { *p++ = '0'; return p; }
  while (v) { tmp[n++] = (char)('0' + (v % 10U)); v = (uint16_t)(v / 10U); }
  while (n) *p++ = tmp[--n];
  return p;
}

/* one-decimal fixed point, e.g. "14.2", "-0.0" */
static char *SFix1(char *p, uint8_t neg, uint8_t ip, uint8_t fp)
{
  if (neg) *p++ = '-';
  p = UDec(p, (uint16_t)ip);
  *p++ = '.';
  *p++ = (char)('0' + (uint8_t)(fp % 10U));
  return p;
}

/* send one LF-terminated text line on USART1 (short blocking burst) */
static void UartSendLine(const char *s)
{
  uint16_t n = 0U;
  const char *q = s;
  while (*q) { n++; q++; }
  if (n) (void)HAL_UART_Transmit(&huart1, (uint8_t *)(void *)s, n, 50U);
}

static void LStrCpy(char *d, const char *s) { while (*s) *d++ = *s++; *d = '\0'; }
static uint8_t LStrCmp(const char *a, const char *b)
{
  while (*a && (*a == *b)) { a++; b++; }
  return (*a == *b) ? 1U : 0U;
}
static char *SDec3(char *p, int16_t v)    /* signed, space-padded width 3 */
{
  uint8_t neg = 0U;
  uint16_t a;
  if (v < 0) { neg = 1U; a = (uint16_t)(-v); } else { a = (uint16_t)v; }
  if (a >= 100U) {
    /* 3 full digits, e.g. humidity 100 */
    p[0]=(char)('0'+a/100U);
    p[1]=(char)('0'+(a/10U)%10U);
    p[2]=(char)('0'+a%10U);
  } else {
    /* ONE leading sign/space + tens + units (the old code left out tens) */
    p[0]= neg ? '-' : ' ';
    p[1]=(char)('0'+a/10U);
    p[2]=(char)('0'+a%10U);
  }
  return p + 3;
}

/* ---------------- helpers --------------------------------------------------- */
static uint8_t IsLeapYear(uint8_t y)
{
  uint16_t yy = (uint16_t)(2000U + y);
  return (uint8_t)(((yy % 4U == 0U) && (yy % 100U != 0U)) || (yy % 400U == 0U));
}

static uint8_t DaysInMonth(uint8_t y, uint8_t m)
{
  static const uint8_t dim[12] = { 31U,28U,31U,30U,31U,30U,31U,31U,30U,31U,30U,31U };
  uint8_t d;
  if (m < 1U || m > 12U) return 0U;
  d = dim[m - 1U];
  if (m == 2U && IsLeapYear(y)) d = 29U;
  return d;
}

/* Full-packet validation. Range checks MUST precede array indexing. */
static uint8_t PacketValid(const uint8_t *p)
{
  if (p[0] > 99U) return 0U;                       /* year 2000..2099 */
  if (p[1] < 1U || p[1] > 12U) return 0U;          /* month */
  if (p[2] < 1U || p[2] > DaysInMonth(p[0], p[1])) return 0U; /* day */
  if (p[3] < 1U || p[3] > 7U) return 0U;           /* week 1..7 */
  if (p[4] > 23U) return 0U;                       /* hour */
  if (p[5] > 59U) return 0U;                       /* minute */
  if (p[6] > 59U) return 0U;                       /* second */
  return 1U;
}

static void DrawTime(void)
{
  char s[16];
  char *p = s;
  p = UDec2(p, now.hour);   *p++ = ':';
  p = UDec2(p, now.minute); *p++ = ':';
  p = UDec2(p, now.second); *p = '\0';
  LCD_ShowString(80U, 64U, s, FONT32, LCD_COLOR_RED, LCD_COLOR_GREEN);
  SEG_SetTime(now.hour, now.minute, now.second);
}

static void DrawDate(void)
{
  char s[32];
  char *p = s;
  p = SPut(p, "20");
  p = UDec2(p, now.year);   *p++ = '-';
  p = UDec2(p, now.month);  *p++ = '-';
  p = UDec2(p, now.day);    *p++ = ' ';
  p = SPut(p, WeekName[now.week - 1U]);
  *p = '\0';
  /* Clear the whole y=100..116 band first: no stale characters after
     "Wednesday" (9 chars) changes to "Monday" (6 chars). */
  LCD_ShowStringCenter(100U, s, FONT16, LCD_COLOR_BLUE,
                       LCD_COLOR_WHITE, LCD_COLOR_WHITE);
}

static void DrawDhtValues(void)
{
  char s[24];
  char *p;
  if (dht11.valid) {
    int16_t temp = (int16_t)dht11.raw[2];
    if (dht11.raw[3] & 0x80U) temp = (int16_t)(-temp);
    p = SPut(s, "TEMP:");
    p = SDec3(p, temp);
    *p++ = ' '; *p++ = 'C'; *p = '\0';
    LCD_ShowString(16U, 120U, s, FONT24, LCD_COLOR_WHITE, LCD_COLOR_BLUE);
    p = SPut(s, "HUMI:");
    p = SDec3(p, (int16_t)dht11.raw[0]);
    *p++ = ' '; *p++ = '%'; *p = '\0';
    LCD_ShowString(16U, 144U, s, FONT24, LCD_COLOR_WHITE, LCD_COLOR_BLUE);
  } else {
    LCD_ShowString(16U, 120U, "TEMP: -- C", FONT24, LCD_COLOR_WHITE, LCD_COLOR_BLUE);
    LCD_ShowString(16U, 144U, "HUMI: -- %", FONT24, LCD_COLOR_WHITE, LCD_COLOR_BLUE);
  }
}

static void DrawDhtStatus(void)
{
  char s[24];
  uint32_t tick = HAL_GetTick();
  if (!dht11.valid && dht11.attempts == 0U) {
    LStrCpy(s, "DHT11: WAIT");
  } else if (dht11.status == 0U) {
    char *p = SPut(s, "DHT11: OK");
    p = SPut(p, "  <");
    p = UDec2(p, (uint16_t)(dht11.successes % 100U));
    *p++ = '>'; *p = '\0';
  } else if (dht11.status == 1U &&
             (uint32_t)(tick - debug_pause_at) < 5000U) {
    LStrCpy(s, "DHT11: PAUSE(debug)");   /* halted by breakpoint */
  } else if (dht11.status == 1U) {
    LStrCpy(s, "DHT11: TIMEOUT");        /* genuine standalone failure */
  } else if (dht11.status == 2U) {
    LStrCpy(s, "DHT11: PULSE ERR");
  } else {
    LStrCpy(s, "DHT11: SUM ERR");
  }
  if (!LStrCmp(s, last_status)) {
    /* Clear the whole status band first: a shorter message (OK <nn>) must
       not leave the tail of a longer one (e.g. PAUSE(debug)) behind. */
    LCD_Fill(16U, 208U, lcddev_width, 224U, LCD_COLOR_BLUE);
    LCD_ShowString(16U, 208U, s, FONT16, LCD_COLOR_WHITE, LCD_COLOR_BLUE);
    LStrCpy(last_status, s);
  }
}

/* ---------------- uplink messages (text protocol, LF terminated) ------------ */
/* ENV,<seq>,<temp>,<hum>,OK     e.g. ENV,12,14.2,58.0,OK  */
static void SendEnv(void)
{
  char line[32];
  char *q = line;
  uint8_t t_int  = dht11.raw[2];
  uint8_t t_frac = (uint8_t)(dht11.raw[3] & 0x7FU);
  uint8_t t_neg  = (uint8_t)((dht11.raw[3] & 0x80U) ? 1U : 0U);
  q = SPut(q, "ENV,");
  q = UDec(q, (uint16_t)(dht11.successes % 10000U));
  *q++ = ',';
  q = SFix1(q, t_neg, t_int, t_frac);
  *q++ = ',';
  q = SFix1(q, 0U, dht11.raw[0], dht11.raw[1]);
  q = SPut(q, ",OK\n");
  *q = '\0';
  UartSendLine(line);
}

/* ERR,DHT11,<code>   code = 1 timeout, 2 pulse, 3 checksum */
static void SendErr(void)
{
  char line[20];
  char *q = line;
  q = SPut(q, "ERR,DHT11,");
  q = UDec(q, (uint16_t)dht11.status);
  *q++ = '\n'; *q = '\0';
  UartSendLine(line);
}

/* ---------------- public API ------------------------------------------------ */
void App_Init(void)
{
  /* Boot banner. The host uses it to detect a reset and clear stale sync UI. */
  UartSendLine("Hello World\n");
  LCD_Init();
  LCD_Clear(LCD_COLOR_WHITE);
  LCD_Fill(0U, 120U, lcddev_width, lcddev_height, LCD_COLOR_BLUE);
  LCD_ShowStringCenter(24U, "USART Clock + DHT11 Monitor", FONT16,
                       LCD_COLOR_BLUE, LCD_COLOR_WHITE, LCD_COLOR_WHITE);
  LCD_Fill(80U, 64U, 248U, 96U, LCD_COLOR_GREEN);
  DrawTime();
  DrawDate();
  DrawDhtValues();
  DrawDhtStatus();
  last_tick = HAL_GetTick();
}

void App_RxIRQ(uint8_t byte)
{
  uint16_t next = (uint16_t)((rxq_head + 1U) % RXQ_SIZE);
  if (next == rxq_tail) { uart_overflows++; return; }  /* full: record, never silent */
  rxq[rxq_head] = byte;
  rxq_head = next;
}

void App_UartError(void)
{
  uart_errors++;
}

void App_Tick1s(void)
{
  now.second++;
  if (now.second >= 60U) { now.second = 0U; now.minute++; }
  if (now.minute >= 60U) { now.minute = 0U; now.hour++; }
  if (now.hour >= 24U) {
    now.hour = 0U;   /* base version: date stays unchanged at midnight */
  }
}

void App_Task(void)
{
  uint32_t tick = HAL_GetTick();
  uint32_t delta = tick - last_tick;
  uint8_t b;
  uint8_t date_key;

  /* Detect a CPU halt (breakpoint): DWT/tick pause corrupts one DHT11 cycle. */
  if (delta > 300U) debug_pause_at = tick;
  last_tick = tick;

  /* ---- consume exactly ONE queued byte per loop iteration ---- */
  if (rxq_head != rxq_tail) {
    b = rxq[rxq_tail];
    rxq_tail = (uint16_t)((rxq_tail + 1U) % RXQ_SIZE);

    packet[pos] = b;
    pos++;
    uart_bytes++;

    /* cumulative ACK counter, wraps 255 -> 0; now a text line, not one raw byte */
    ack++;
    {
      char line[12];
      char *q = line;
      q = SPut(q, "ACK,");
      q = UDec(q, (uint16_t)ack);
      *q++ = '\n'; *q = '\0';
      UartSendLine(line);
    }

    if (pos >= 7U) {
      pos = 0U;
      if (PacketValid(packet)) {
        /* guard the 7-field commit against TIM6 preemption */
        __HAL_TIM_DISABLE_IT(&htim6, TIM_IT_UPDATE);
        now.year   = packet[0];
        now.month  = packet[1];
        now.day    = packet[2];
        now.week   = packet[3];
        now.hour   = packet[4];
        now.minute = packet[5];
        now.second = packet[6];
        __HAL_TIM_ENABLE_IT(&htim6, TIM_IT_UPDATE);
        uart_frames++;
        DrawTime();
        DrawDate();
        UartSendLine("TIME,OK\n");        /* real date packet accepted */
      } else {
        uart_rejects++;   /* illegal full packet: state untouched */
        UartSendLine("TIME,INVALID\n");   /* probe packets also land here */
      }
    }
  }

  /* ---- refresh time when second changes ---- */
  if (now.second != last_sec || now.minute != last_min || now.hour != last_hour) {
    last_sec = now.second; last_min = now.minute; last_hour = now.hour;
    DrawTime();
  }

  /* ---- refresh date when any date field changes (incl. key-adjusted time) */
  date_key = (uint8_t)(now.year ^ now.month ^ now.day ^ now.week);
  if (date_key != last_date_key) { last_date_key = date_key; DrawDate(); }

  /* ---- DHT11 state machine: non-blocking, driven by HAL_GetTick ---- */
  DHT11_Task();
  /* one ENV per successful sample, one ERR per failed attempt */
  if (dht11.successes != last_successes) {
    last_successes = dht11.successes;
    SendEnv();
  }
  if (dht11.failures != last_failures) {
    last_failures = dht11.failures;
    SendErr();
  }
  DrawDhtValues();
  DrawDhtStatus();

  /* ---- keys PE0/PE1/PE2: pull-up, falling edge, debounced in main loop ---- */
  {
    static uint16_t key_prev = 0x0007U;
    static uint32_t key_tick = 0U;
    uint16_t cur = 0U;
    if (HAL_GPIO_ReadPin(KEY_HOUR_GPIO_Port, KEY_HOUR_Pin) == GPIO_PIN_RESET) cur |= 0x0001U;
    if (HAL_GPIO_ReadPin(KEY_MIN_GPIO_Port,  KEY_MIN_Pin)  == GPIO_PIN_RESET) cur |= 0x0002U;
    if (HAL_GPIO_ReadPin(KEY_SEC_GPIO_Port,  KEY_SEC_Pin)  == GPIO_PIN_RESET) cur |= 0x0004U;
    if (cur != key_prev) {
      if ((tick - key_tick) > 150U) {
        if ((key_prev & 0x0001U) && !(cur & 0x0001U)) { now.hour = (uint8_t)((now.hour + 1U) % 24U); DrawTime(); }
        if ((key_prev & 0x0002U) && !(cur & 0x0002U)) { now.minute = (uint8_t)((now.minute + 1U) % 60U); DrawTime(); }
        if ((key_prev & 0x0004U) && !(cur & 0x0004U)) { now.second = (uint8_t)((now.second + 1U) % 60U); DrawTime(); }
        key_tick = tick;
      }
      key_prev = cur;
    }
  }
}
