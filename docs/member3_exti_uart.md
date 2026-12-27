# 成员 3：急停（EXTI13）+ 串口遥测与命令（LPUART1）+ 并发安全

> 本文记录成员 3 功能分支的原始设计。当前整合版的实际接口、急停与 RESET 行为见 [状态机模块与接口约定](fsm_and_interfaces.md)。

## 1. 文件

| 文件 | 内容 |
|---|---|
| `Src/estop.c`, `Inc/estop.h` | 急停中断：停风扇、置 `g_estop_latched`、按压计数、`estop_try_clear()` |
| `Src/comms.c` | 实现 `app_interfaces.h` 里的 `comms_init / comms_poll / comms_send_telemetry / comms_send_alert` |
| `Src/main.c` | 新增 `hlpuart1`、`MX_GPIO_Init()`（PC13 外部中断）、`MX_LPUART1_UART_Init()`，按 CubeMX 生成的格式写 |
| `Src/stm32l5xx_hal_msp.c` | 新增 `HAL_UART_MspInit / MspDeInit`（PG7/PG8、LPUART1 时钟、NVIC） |
| `Src/stm32l5xx_it.c`, `Inc/stm32l5xx_it.h` | 新增 `EXTI13_IRQHandler`、`LPUART1_IRQHandler` |
| `Inc/stm32l5xx_hal_conf.h` | 打开 `HAL_UART_MODULE_ENABLED` |
| `Drivers/.../stm32l5xx_hal_uart.c`, `stm32l5xx_hal_uart_ex.c` | 从 STM32Cube FW_L5 V1.6.0 原样复制（和仓库里其他 HAL 文件同一版本） |
| `WIC3003.ioc` | 记录 LPUART1、PC13 = GPIO_EXTI13、NVIC 优先级（CubeMX 6.18.1 能正常打开并生成代码，生成结果和手写的一致） |
| `MDK-ARM/WIC3003.uvprojx` | 新分组 `App Comms EXTI`（comms.c、estop.c），`STM32L5 HAL` 组加两个 UART 文件 |

`app_stubs.c` 里的弱定义会被这些强定义自动替换，不用改。

## 2. 引脚与中断优先级（数字越小越优先）

| 中断 | 优先级 | 配置 |
|---|---|---|
| EXTI13（急停 B1，PC13） | **0** | 上升沿触发，无内部上下拉（B1 按下为高电平，板上有下拉电阻） |
| SysTick | 0 | HAL 默认，`HAL_GetTick()` 的时基 |
| LPUART1（PG7 TX / PG8 RX） | 1 | 115200 8N1，ST-LINK 虚拟串口 |
| ADC1_2（成员 1） | 3 | 原有设置 |

## 3. 急停是怎么工作的

每一个上升沿，中断里按顺序做：

1. **立即停风扇**：临时关掉 TIM3 CCR1 的预装载（OC1PE），写 `CCR1 = 1500`，再恢复原来的 CCMR1。这样写入当场生效，不用等下一个 20 ms 周期；正在输出的脉冲如果已经超过 1.5 ms 会马上结束。
2. `g_estop_latched = 1`：主循环里的 FSM 看到后进入 EMERGENCY_FAULT，LED、蜂鸣器、串口告警都由 FSM 处理，中断里不做。
3. 计数：距离上一个边沿超过 50 ms 才算新的一次按下（按键抖动不会重复计数）。

**消抖从不挡住第 1、2 步**：抖动时多执行几次停风扇和置位没有坏处。这样即使在 `HAL_GetTick()` 49.7 天回绕的边界上，急停也一定生效。

反汇编（`fromelf -c`）结果：从中断入口到写入 CCR1 共 **23 条指令**，110 MHz 下约 0.5 µs。

## 4. 串口

- **遥测**（每 500 ms，由 `app.c` 调用）：`[TIME_MS, STATE, GAS_PPM, FAN_SPEED_PCT, FAULT_FLAG]\r\n`，按作业 PDF 的格式，逗号后有空格，例如 `[123456, NORMAL, 245, 0, 0]`。
- **发送不阻塞**：消息先拷进 512 字节环形缓冲区，再用 `HAL_UART_Transmit_IT` 一段一段发出去，主循环从不等待串口。缓冲区放不下时整条消息丢弃（不会发出半行），`STATUS` 里的 `tx_lost` 计数。
- **接收**：每收到 1 个字节进一次中断，中断里只把字节放进 64 字节环形缓冲区并重新开启接收；拼行和执行命令在主循环的 `comms_poll()` 里做。
- **命令**（大小写都可以；CR、LF、CR+LF 结尾都可以；支持退格）：

| 命令 | 回复 |
|---|---|
| `RESET` | `> RESET received`，置 `g_reset_request = 1`，由 FSM 读取并清零。**如果急停按钮还按着**：`> RESET refused: release the E-STOP button first` |
| `STATUS` | 急停锁存状态、按压次数、按钮状态、串口错误数、收/发丢失数 |
| `HELP` | 命令列表 |
| 其他 | `> unknown command, type HELP` |

## 5. 需要其他成员配合的地方

**成员 2（TIM3 PWM）**
- 急停中断直接写 `TIM3->CCR1`（不经过 `htim3`），所以 TIM3 必须按约定：PSC = 109、ARR = 19999（1 tick = 1 µs，50 Hz），通道 1 输出到 PA6。
- Output compare preload 开或关都可以：中断会临时绕开预装载，写完再恢复你的设置。
- `HAL_GPIO_EXTI_Rising_Callback` 已经定义在 `estop.c`。如果以后还要别的外部中断引脚，请在那里加分支，不要再定义一个同名函数（会重复定义）。

**成员 4（FSM）**：建议改一行，关掉一个竞争窗口
- 现在 FAULT 状态收到 RESET 时直接执行 `g_estop_latched = 0u;`。如果在“串口确认按钮已松开”和“FSM 清零”之间的几微秒内又按下急停，中断刚置位的标志会被马上清掉，这次急停就丢了，之后 `enter_state(STATE_INIT)` 会让风扇重新转起来。
- 建议改成：

  ```c
  case STATE_EMERGENCY_FAULT:
      if (reset_req && estop_try_clear()) {   /* 原来是 if (reset_req) { g_estop_latched = 0u; */
          enter_state(STATE_INIT, now);
          break;
      }
  ```

  `estop_try_clear()` 在关中断的情况下检查“按钮已松开，且 50 ms 内没有新的边沿”，满足才清零。`fsm.c` 要加 `#include "estop.h"`，`test/host_sim.c` 需要加一个 `estop_try_clear()` 的桩函数。

**所有人**
- `.ioc` 里打开了 “Set all free pins as analog”，但 SYS → Debug 没有设成 Serial Wire。如果用 CubeMX 重新生成代码，PA13/PA14（SWD）也会被设成模拟输入，烧录一次以后 ST-LINK 就连不上了（要在 Keil 里用 Connect: under Reset 才能恢复）。**重新生成前先在 CubeMX 里把 SYS → Debug 设为 Serial Wire。**
- Flash 用量：现在 Code + RO ≈ 25.6 KB，MDK-Lite 上限 32 KB。如果加入 TIM 等代码后链接报 `L6050U`，把 Options → C/C++ (AC6) → Optimization 改成 `-Oz image size`。

## 6. 上板测试（对应 `integration_test_plan.md`）

Tera Term：Setup → Serial port 选 “STMicroelectronics STLink Virtual COM Port”，115200、8 bit、无校验、1 stop；Setup → Terminal → Transmit 选 CR+LF，勾选 Local echo（程序不回显输入的字符）。上电后应看到：

```
=== WIC3003 Smart Industrial Safety Node ===
type HELP for the command list
```

| 编号 | 操作 | 预期 |
|---|---|---|
| A4 | 按一下 B1，再输入 `STATUS` | `presses` 每按一下只加 1，出现 `[ALERT] ... -> EMERGENCY_FAULT` |
| A5 | 输入 `RESET` | `> RESET received` |
| 附加 | 按住 B1 不放，输入 `RESET` | `> RESET refused: ...`，系统保持 FAULT |
| B9–B11 | 见测试计划 | 遥测 `FAULT_FLAG = 1`，风扇保持停 |
| B10 | CRITICAL（风扇全速）时按急停 | 风扇立刻停（中断直接写 CCR1） |
| B12 | FAULT 时松开按钮后输入 `RESET` | 回到 INIT |
| B13 | NORMAL 时输入 `RESET`，再按急停 | 保持 FAULT（FSM 每轮都会取走旧的 RESET） |
| B15 | 快速连按 10 次 | 不死机，始终 FAULT，`STATUS` 计数正常 |
