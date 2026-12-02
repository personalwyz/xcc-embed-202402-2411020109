# 08-10_02_PWM_BreathingLED 工程说明

STM32F407ZET6 / TIM10_CH1 PWM 呼吸灯 + K1 三模式循环切换。
基线来自 `D:\STM32\Labs\08-10_01_EXIT_TIM_Blink`（同版本 HAL，实验 3）。

## 1. 目录

```
PWM\
├─ 08-10_02_PWM_BreathingLED.ioc   CubeMX 配置（可用 CubeMX 打开核对）
├─ Core\
│   ├─ Inc\  main.h  app.h  stm32f4xx_hal_conf.h  stm32f4xx_it.h
│   └─ Src\  main.c  app.c  stm32f4xx_it.c  stm32f4xx_hal_msp.c  system_stm32f4xx.c
├─ Drivers\   STM32F4 HAL V1.8.5（FW_F4 V1.28.3）
└─ MDK-ARM\   08-10_02_PWM_BreathingLED.uvprojx  ← 双击打开编译
```

## 2. 关键配置

| 项目 | 值 | 说明 |
| --- | --- | --- |
| 时钟 | HSE 25 MHz，PLL 25/336/2 | SYSCLK 168 MHz，APB1 42 MHz，APB2 84 MHz |
| TIM6 | PSC=83，ARR=999，更新中断 | 84 MHz / 84 / 1000 = 1 kHz → 1 ms |
| TIM10 | PSC=20，ARR=799，PWM Mode1，OCPolarity=Low | 168 MHz / 21 / 800 = 10 kHz |
| PF6 | AF3_TIM10_CH1（不再做普通 GPIO 输出） | LED L7 低电平点亮 |
| PE0 | EXTI0 下降沿，上拉 | K1 按下为低 |

## 3. 参数计算

```
TIM6 节拍   = (83+1) x (999+1) / 84 MHz  = 1 ms
PWM 频率    = 168 MHz / [(20+1) x (799+1)] = 10 kHz   (周期 100 us)
有效占空比  = CCR1 / (ARR+1) = CCR1 / 800
  CCR1=0   -> 0 %   （恒高，LED 灭）
  CCR1=200 -> 25 %
  CCR1=400 -> 50 %
  CCR1=800 -> 100 % （CCR1 > ARR，比较永不匹配 -> 恒有效低电平）
呼吸单向    = (800 / 步长) x 5 ms
  步长 4 -> 200 步 x 5 ms = 1 s，完整周期 2 s
  步长 2 -> 400 步 x 5 ms = 2 s，完整周期 4 s
```

## 4. 三个开关（都在 `Core/Inc/app.h`）

| 宏 | 取值 | 用途 |
| --- | --- | --- |
| `APP_BREATH_SPEED` | `1` | 基础版，呼吸周期约 2 s（提交默认） |
| | `2` | 改速版，呼吸周期约 4 s（间隔仍 5 ms，只把步长 4 改成 2） |
| `APP_FIXED_TEST` | `0` | 综合程序，三模式正常 |
| | `1` | 任务 1 固定占空比测试：锁死 `APP_FIXED_CCR`，灯效不再改写 CCR1 |
| `APP_FIXED_CCR` | `0/200/400/800` | 配合上一项，依次测四档亮度 |

改完重新编译下载即可，不需要动 CubeMX。

## 5. 任务 1 测试步骤

1. `APP_FIXED_TEST` 改 `1`，`APP_FIXED_CCR` 依次取 `0 / 200 / 400 / 800`，每次编译下载，记录亮度。
2. 测完把 `APP_FIXED_TEST` 改回 `0`，恢复三模式综合程序。

## 6. 说明

CubeMX 6.18 的命令行脚本（`-q`）生成时没有输出 TIM10 的 PWM 通道段
（日志 `IP not found : TIM`），因此 `MX_TIM10_Init()` 里保留 HAL 生成的时基部分，
通道参数（Mode1 / Low / Pulse=0）写在 `/* USER CODE BEGIN TIM10_Init 2 */` 区。
注意 `HAL_TIM_PWM_Init()` 与 `HAL_TIM_Base_Init()` 实现等价，都只做 `TIM_Base_SetConfig()`，
PWM 与普通定时的差别在 `HAL_TIM_PWM_ConfigChannel()`，该调用内部会置 `CCMR1.OC1PE`，
即完成了实验要求的“启用 CCR1 预装载”。用 CubeMX 图形界面重新生成时请核对是否出现重复配置段。
