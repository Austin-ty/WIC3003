# 引脚分配表 & 外设配置建议

板子：NUCLEO-L552ZE-Q（STM32L552ZET6Q，Cortex-M33，最高 110 MHz）
本地整合工程配置了 PA3 ADC、PC13 急停和 LPUART1。TIM3、LED 和蜂鸣器配置由执行器模块接入。

> 标 ⚠️ 的是和 PDF 不一样、或者必须核对的地方。

## 1. 引脚分配矩阵（报告也要用）

| 功能 | MCU 引脚 | 外设 / 模式 | 负责人 | 备注 |
|---|---|---|---|---|
| 气体浓度（电位器） | PA3 | ADC1 单端输入（CubeMX 里一般显示为 ADC1_IN8） | 成员1 | 板子 Arduino 区一般标 A0，接线前对照板上丝印核对 |
| 排气风扇（SG90 360°） | PA6 | TIM3_CH1，PWM 50 Hz | 成员2 | 舵机电源接板子 5V，地和板子共地 |
| 急停按钮 | PC13 | GPIO_EXTI13 | 成员3 | 板载蓝色 USER 按钮 B1 |
| 蜂鸣器 | PB3 | GPIO 推挽输出 | 成员2 | 经 2N2222 三极管驱动；⚠️ PB3 也是 SWO 调试脚，见第 2 节 |
| 绿灯（NORMAL） | PC7 | GPIO 推挽输出 | 成员2 | 板载 LED，高电平亮 |
| 蓝灯（WARNING） | PB7 | GPIO 推挽输出 | 成员2 | 板载 LED，高电平亮 |
| 红灯（CRITICAL） | PA9 | GPIO 推挽输出 | 成员2 | 板载 LED，高电平亮 |
| 串口 TX | ⚠️ PG7 | LPUART1 115200 8N1 | 成员3 | 见下方说明 |
| 串口 RX | ⚠️ PG8 | LPUART1 | 成员3 | |
| 调试 | PA13 / PA14 | SWD | — | 不要占用 |

三颗 LED 用的都是板载灯，不用外接电阻。

### ⚠️ 串口：PDF 写 UART3（PD8/PD9），但这块板子的 USB 虚拟串口其实是 LPUART1（PG7/PG8）

- ST-LINK 的虚拟串口（插上 USB 后电脑里出现的 COM 口）出厂时接在 **LPUART1 的 PG7/PG8**，不是 USART3。
- 要用 PD8/PD9 的 USART3，有两种办法：额外接一个 USB 转 3.3V TTL 模块；或者改板子上的焊桥（SB124/SB126 和 SB127/SB129）。两种都麻烦，不推荐。
- **建议直接用 LPUART1**，在报告里注明："VCP on this board is routed to LPUART1 (PG7/PG8), therefore LPUART1 was used instead of USART3." 代码里只是换了个句柄（`hlpuart1`），其他不受影响。
- **坑**：Port G 的 PG2~PG15 由 VDDIO2 供电，默认没打开。初始化 GPIOG 之前必须调用：
  ```c
  __HAL_RCC_PWR_CLK_ENABLE();
  HAL_PWREx_EnableVddIO2();
  ```
  CubeMX 生成的代码如果没有这两行（看 `stm32l5xx_hal_msp.c` 的 `HAL_MspInit`），就手动加在 `MX_GPIO_Init()` 前的 USER CODE 区里。不加的话串口完全没输出。

资料来源：NuttX、RIOT 的 NUCLEO-L552ZE-Q 板级文档，以及 ST 社区论坛（引用 UM2581 第 26 页）。最终以 ST 官方 UM2581 为准。

## 2. CubeMX 逐项配置

### System Core
- **SYS → Debug：Serial Wire**（⚠️ 不能选 "Trace Asynchronous Sw"，否则 PB3 被 SWO 占用，蜂鸣器没法用）
- **SYS → Timebase Source：SysTick**（`HAL_GetTick()` 每 1 ms 加 1）
- **RCC**：用 Nucleo 默认的板级配置即可
- **TrustZone**：已关闭（基础工程）

### Clock Configuration
- SYSCLK = **110 MHz**（PLL）
- APB1 预分频 = 1 → TIM3 时钟 = **110 MHz**（如果实际不是 110 MHz，按下面的公式改 PSC）

### TIM3（成员2）
- Channel1：**PWM Generation CH1**（引脚 PA6）
- Prescaler (PSC) = **109** → 计数频率 110 MHz / (109+1) = **1 MHz**，1 个计数 = 1 µs
- Counter Period (ARR) = **19999** → PWM 频率 1 MHz / 20000 = **50 Hz**（20 ms）
- Pulse = **1500**（上电默认停）
- ⚠️ **Output compare preload：Disable**。CubeMX 默认是 Enable，那样急停 ISR 写入的 CCR1 要等到下一个 20 ms 周期才生效，达不到评分表"急停响应 < 1 ms"的要求。关掉之后写入立即生效：如果计数器已经超过 1500，输出马上变低，当前脉冲立刻被截断。代价是调速时可能出现一个长度不准的脉冲，对连续旋转舵机没有影响。
- 好处：`CCR` 直接等于脉宽微秒数，`fan_set_pulse_us(1650)` 就是写 `CCR1 = 1650`
- 通用公式：`f_PWM = f_TIM / ((PSC+1)(ARR+1))`

### ADC1（成员1）
- PA3 对应通道设为 **Single-ended**
- Resolution：**12 bit**
- Continuous Conversion：Disable（软件每 100 ms 触发一次）
- Sampling Time：选较长的一档（例如 47.5 或 92.5 cycles），电位器的输出阻抗比较高，采样时间长一些读数更稳

### GPIO
- PC7、PB7、PA9、PB3：GPIO_Output，推挽，无上下拉，初始低电平
- PC13：**GPIO_EXTI13**
  - 触发边沿：**Rising and falling**。B1 按下为高电平，上升沿立即急停，下降沿记录松手时间。
  - 上下拉：No pull（板上已有电阻）

### LPUART1（成员3）
- Mode：Asynchronous，PG7 = TX，PG8 = RX
- **115200**，8 位数据，无校验，1 位停止
- 执行器初始化后，`estop_init()` 启用 EXTI13，`comms_init()` 启用 LPUART1 中断。CubeMX 重新生成后检查这两个中断的启用顺序，以及 LPUART1 IRQ 仍分派给 `comms_uart_irq()`。

### NVIC 优先级（数字越小越优先）
| 中断 | 建议优先级 | 理由 |
|---|---|---|
| EXTI13（急停） | **0** | 安全最优先，可以抢占其他所有中断 |
| LPUART1 | 1 | 接收字符不能丢 |
| SysTick | 保持默认 | 只负责计时 |

## 3. 接线要点（检查表）

- [ ] 电位器：两端接 3.3V 和 GND，中间脚接 PA3。**不能接 5V**（ADC 最高 3.3V）
- [ ] 舵机：红线接 5V，棕线接 GND，橙线（信号）接 PA6
- [ ] 蜂鸣器：PB3 → 1 kΩ → 2N2222 基极；发射极接 GND；蜂鸣器接在 5V 和集电极之间
- [ ] 所有模块与板子**共地**
- [ ] 导线短、整齐，没有悬空的输入脚（评分表"Circuit Breadboarding & Stability" 4 分）
