/**
  ******************************************************************************
  * @file    app.h
  * @brief   按键灯效应用层（常亮 / 闪烁 / 呼吸）对外接口
  *
  * 分工：
  *   EXTI0 中断        -> 只记录"有候选边沿"标志
  *   TIM6 中断(1ms)    -> 只累加应用时间戳
  *   主循环 App_Loop() -> 消抖、切模式、按时间修改 CCR1
  *   TIM10 硬件        -> 按 PSC/ARR/CCR1 自主输出 PWM，不占 CPU
  ******************************************************************************
  */
#ifndef __APP_H
#define __APP_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* ========================= 可调参数 ========================= */

/* CCR1 满量程 = ARR + 1 = 799 + 1 = 800，对应 100% 有效占空比 */
#define APP_PWM_FULL        800u

/* 呼吸：CCR1 更新间隔，5 ms */
#define APP_BREATH_STEP_MS  5u

/* 闪烁：半个周期 500 ms，完整周期约 1 s */
#define APP_BLINK_HALF_MS   500u

/* 按键消抖确认时间：连续 20 ms 同一电平 */
#define APP_KEY_CONFIRM_MS  20u

/* 呼吸速度选择（任务 4）
 *   1 = 基础版：步长 4，800/4 = 200 步 x 5 ms = 1 s 单向，完整周期约 2 s
 *   2 = 改速版：步长 2，800/2 = 400 步 x 5 ms = 2 s 单向，完整周期约 4 s
 * 注意：只改步长，不改 5 ms 更新间隔，也不改 TIM6 的 1 ms 节拍。 */
#define APP_BREATH_SPEED    1

#if   (APP_BREATH_SPEED == 1)
  #define APP_BREATH_STEP   4u
#elif (APP_BREATH_SPEED == 2)
  #define APP_BREATH_STEP   2u
#else
  #error "APP_BREATH_SPEED 只能是 1 或 2"
#endif

/* 单向呼吸时间（ms），用于核对理论周期 */
#define APP_BREATH_HALF_MS  ((APP_PWM_FULL / APP_BREATH_STEP) * APP_BREATH_STEP_MS)

/* 任务 1：固定占空比测试开关
 *   0 = 正常三模式灯效（综合程序，提交版本）
 *   1 = 只输出 APP_FIXED_CCR 这一个比较值，灯效逻辑不再改写 CCR1，
 *       用来观察 0 / 200 / 400 / 800 四档亮度趋势，测完改回 0。 */
#define APP_FIXED_TEST      0
#define APP_FIXED_CCR       200u

/* ========================= 类型与接口 ========================= */

typedef enum
{
  APP_MODE_STEADY = 0,   /* 常亮  CCR1 = 800 */
  APP_MODE_BLINK,        /* 闪烁  500 ms 翻转 */
  APP_MODE_BREATH,       /* 呼吸  5 ms 更新一次 */
  APP_MODE_NUM
} app_mode_t;

void       App_Init(void);       /* 启动 PWM 与 1 ms 节拍，进入默认灯效 */
void       App_Loop(void);       /* 主循环调用，非阻塞 */
uint32_t   App_Millis(void);     /* 应用时间戳（ms） */
app_mode_t App_GetMode(void);    /* 当前模式 */
uint16_t   App_GetCcr(void);     /* 当前 CCR1 */

#ifdef __cplusplus
}
#endif

#endif /* __APP_H */
