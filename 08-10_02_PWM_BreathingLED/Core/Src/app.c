/**
  ******************************************************************************
  * @file    app.c
  * @brief   按键灯效应用层实现：常亮 / 闪烁 / 呼吸，K1 循环切换
  *
  * 结构说明（对应实验报告"程序结构"一节）：
  *   1) HAL_GPIO_EXTI_Callback() : 只在 PE0 出现下降沿时置位 s_key_edge，
  *      不延时、不消抖、不跑灯效，执行时间约 1 us。
  *   2) HAL_TIM_PeriodElapsedCallback() : TIM6 每 1 ms 让 s_app_ms 加 1，
  *      为消抖和灯效提供统一时间基准。
  *   3) App_Loop() : 主循环反复调用。先以短临界区取走并清零 s_key_edge，
  *      再按 1 ms 粒度采样 PE0 完成 20 ms 消抖，确认按下后切换模式，
  *      最后按当前模式的时间条件更新 CCR1。整个过程没有阻塞延时。
  *   4) TIM10 硬件 : 一旦 HAL_TIM_PWM_Start() 之后，PWM 波形由硬件
  *      按 PSC=20 / ARR=799 / CCR1 自主产生，与主循环负载无关。
  ******************************************************************************
  */

#include "app.h"
#include "main.h"

/* CubeMX 在 main.c 中定义的句柄 */
extern TIM_HandleTypeDef htim6;    /* 1 ms 应用节拍 */
extern TIM_HandleTypeDef htim10;   /* TIM10_CH1 -> PF6 PWM */

/* ===================== 中断与主循环共享的变量 ===================== */
/* 只写"有没有候选事件"，不记录次数；volatile 只保证每次都从内存读写，
   并不保证"读-改-写"的原子性，所以取走时必须用短临界区。 */
static volatile uint8_t  s_key_edge;    /* 1 = 有未处理的按键边沿 */
static volatile uint32_t s_app_ms;      /* 1 ms 计数，仅 TIM6 中断累加 */

/* ===================== 仅在主循环中使用的状态 ===================== */
static app_mode_t s_mode;               /* 当前模式 */
static uint8_t    s_key_locked;         /* 1 = 已确认按下，等待释放 */
static uint16_t   s_low_ms;             /* 连续低电平计数（ms） */
static uint16_t   s_high_ms;            /* 连续高电平计数（ms） */
static uint32_t   s_last_sample_ms;     /* 上次采样时刻 */
static uint32_t   s_last_blink_ms;      /* 上次翻转时刻 */
static uint32_t   s_last_breath_ms;     /* 上次呼吸更新时刻 */
static uint16_t   s_ccr;                /* 当前比较值 0~800 */
static int8_t     s_dir;                /* 呼吸方向：+1 变亮，-1 变暗 */
static uint8_t    s_blink_on;           /* 闪烁当前相位：1 = 亮 */

/* ===================== 内部函数 ===================== */

/* 写 CCR1。TIM10 已使能 CCR1 预装载（HAL_TIM_PWM_ConfigChannel 内部置
   CCMR1.OC1PE），新值在下一个更新事件(100 us)生效，不会在 PWM 周期中间
   产生毛刺。
   任务 1 固定占空比测试时，本函数忽略实参，始终写 APP_FIXED_CCR。 */
static void pwm_set_ccr(uint16_t ccr)
{
#if (APP_FIXED_TEST != 0)
  (void)ccr;
  __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, (uint16_t)APP_FIXED_CCR);
#else
  __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, ccr);
#endif
}

/* 进入某个模式：重置亮度、方向与计时基准，保证每次切换后效果可重复 */
static void app_enter_mode(app_mode_t mode)
{
  uint32_t now = s_app_ms;

  s_mode = mode;

  switch (mode)
  {
    case APP_MODE_STEADY:
      /* 常亮：CCR1 固定 800，有效占空比 100% */
      s_ccr = APP_PWM_FULL;
      pwm_set_ccr(s_ccr);
      break;

    case APP_MODE_BLINK:
      /* 闪烁：从"亮"开始，以切换时刻为计时基准 */
      s_blink_on     = 1u;
      s_ccr          = APP_PWM_FULL;
      pwm_set_ccr(s_ccr);
      s_last_blink_ms = now;
      break;

    case APP_MODE_BREATH:
      /* 呼吸：从最暗开始变亮 */
      s_ccr           = 0u;
      s_dir           = 1;
      pwm_set_ccr(s_ccr);
      s_last_breath_ms = now;
      break;

    default:
      break;
  }
}

static void app_next_mode(void)
{
  app_enter_mode((app_mode_t)(((uint32_t)s_mode + 1u) % (uint32_t)APP_MODE_NUM));
}

/* 每 1 ms 调用一次：对 PE0 采样，连续 20 ms 同一电平才确认 */
static void app_key_sample(void)
{
  GPIO_PinState level = HAL_GPIO_ReadPin(KEY_K1_GPIO_Port, KEY_K1_Pin);

  if (s_key_locked == 0u)
  {
    /* ---------- 未按下：等待连续低电平 20 ms ---------- */
    if (level == GPIO_PIN_RESET)
    {
      s_high_ms = 0u;
      if (s_low_ms < APP_KEY_CONFIRM_MS)
      {
        s_low_ms++;
      }
      if (s_low_ms >= APP_KEY_CONFIRM_MS)
      {
        /* 确认一次按下：上锁并切换模式，之后不再响应，直到确认释放 */
        s_key_locked = 1u;
        s_low_ms     = APP_KEY_CONFIRM_MS;
        s_high_ms    = 0u;
        app_next_mode();
      }
    }
    else
    {
      s_low_ms = 0u;   /* 中途变高，重新计数 */
    }
  }
  else
  {
    /* ---------- 已按下：等待连续高电平 20 ms 才允许下一次 ---------- */
    if (level == GPIO_PIN_SET)
    {
      s_low_ms = 0u;
      if (s_high_ms < APP_KEY_CONFIRM_MS)
      {
        s_high_ms++;
      }
      if (s_high_ms >= APP_KEY_CONFIRM_MS)
      {
        s_key_locked = 0u;
        s_high_ms    = 0u;
        s_low_ms     = 0u;
      }
    }
    else
    {
      s_high_ms = 0u;  /* 还在按住，长按不会重复触发 */
    }
  }
}

/* ===================== 对外接口 ===================== */

void App_Init(void)
{
  s_key_edge       = 0u;
  s_app_ms         = 0u;
  s_key_locked     = 0u;
  s_low_ms         = 0u;
  s_high_ms        = 0u;
  s_last_sample_ms = 0u;
  s_last_blink_ms  = 0u;
  s_last_breath_ms = 0u;
  s_ccr            = APP_PWM_FULL;
  s_dir            = 1;
  s_blink_on       = 1u;

  /* 1) 启动 TIM10_CH1 PWM 输出（PF6 已由 MSP 配成 AF3 复用） */
  if (HAL_TIM_PWM_Start(&htim10, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }

  /* 2) 上电默认常亮 */
  app_enter_mode(APP_MODE_STEADY);

  /* 3) 最后启动 1 ms 节拍，此时灯效状态已就绪 */
  if (HAL_TIM_Base_Start_IT(&htim6) != HAL_OK)
  {
    Error_Handler();
  }
}

void App_Loop(void)
{
  uint32_t now;

  /* ---------- 1. 取走并清零候选事件（短临界区）----------
     读 s_key_edge 与写 0 必须作为整体完成，否则中断若插在两步之间，
     刚置位的标志会被主循环的 0 覆盖，这一次按键就丢了。 */
  {
    uint32_t primask = __get_PRIMASK();
    uint8_t  edge;

    __disable_irq();
    edge       = s_key_edge;
    s_key_edge = 0u;
    __set_PRIMASK(primask);

    /* 有边沿且当前未上锁时，把消抖窗口对齐到这次边沿 */
    if ((edge != 0u) && (s_key_locked == 0u))
    {
      s_low_ms = 0u;
    }
  }

  now = s_app_ms;

  /* ---------- 2. 每 1 ms 采样一次按键 ---------- */
  if ((uint32_t)(now - s_last_sample_ms) >= 1u)
  {
    s_last_sample_ms = now;
    app_key_sample();
  }

  /* ---------- 3. 按当前模式更新 CCR1（全部非阻塞）---------- */
  switch (s_mode)
  {
    case APP_MODE_STEADY:
      /* CCR1 已为 800，无需重复写 */
      break;

    case APP_MODE_BLINK:
      if ((uint32_t)(now - s_last_blink_ms) >= APP_BLINK_HALF_MS)
      {
        s_last_blink_ms += APP_BLINK_HALF_MS;   /* 累加而不是取 now，周期不累积漂移 */
        s_blink_on = (uint8_t)(s_blink_on == 0u);
        s_ccr      = (s_blink_on != 0u) ? APP_PWM_FULL : 0u;
        pwm_set_ccr(s_ccr);
      }
      break;

    case APP_MODE_BREATH:
      if ((uint32_t)(now - s_last_breath_ms) >= APP_BREATH_STEP_MS)
      {
        int32_t next;

        s_last_breath_ms += APP_BREATH_STEP_MS;

        next = (int32_t)s_ccr + ((int32_t)s_dir * (int32_t)APP_BREATH_STEP);

        if (next >= (int32_t)APP_PWM_FULL)
        {
          next  = (int32_t)APP_PWM_FULL;
          s_dir = -1;                 /* 到顶转暗 */
        }
        else if (next <= 0)
        {
          next  = 0;
          s_dir = 1;                  /* 到底转亮 */
        }
        else
        {
          /* 中间区间保持方向 */
        }

        s_ccr = (uint16_t)next;
        pwm_set_ccr(s_ccr);
      }
      break;

    default:
      break;
  }
}

uint32_t App_Millis(void)
{
  uint32_t primask = __get_PRIMASK();
  uint32_t ms;

  __disable_irq();
  ms = s_app_ms;
  __set_PRIMASK(primask);

  return ms;
}

app_mode_t App_GetMode(void)
{
  return s_mode;
}

uint16_t App_GetCcr(void)
{
  return s_ccr;
}

/* ===================== HAL 回调（全工程只保留这一份）===================== */

/**
  * @brief  EXTI 回调：只记录候选事件，绝不在这里消抖
  */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == KEY_K1_Pin)
  {
    s_key_edge = 1u;
  }
}

/**
  * @brief  TIM 更新回调：TIM6 提供 1 ms 应用节拍
  *         注意：TIM10 只输出 PWM，未开启中断，不会进入这里
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM6)
  {
    s_app_ms++;
  }
}
