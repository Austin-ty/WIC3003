# 状态机模块与接口约定（成员4）

## 文件

| 文件 | 内容 |
|---|---|
| `Inc/app_config.h` | 所有阈值、周期、PWM 脉宽（改参数只改这里） |
| `Inc/app_interfaces.h` | **四个成员之间的接口约定**，请大家按这里的函数名实现 |
| `Inc/fsm.h`、`Src/fsm.c` | 5 状态有限状态机（`typedef enum` + `switch-case`） |
| `Inc/app.h`、`Src/app.c` | 非阻塞调度器：`app_init()` / `app_loop()`，已接入 `main.c` |
| `Src/app_stubs.c` | 所有接口函数的 `__WEAK` 占位实现 |
| `test/host_sim.c` | 电脑上运行的逻辑测试（不加进 Keil 工程） |

Keil 工程里新增了一个 **App FSM** 分组，包含 `app.c`、`fsm.c`、`app_stubs.c`。

## 怎么接入你的模块

在**你自己的 `.c` 文件**里实现 `app_interfaces.h` 中属于你的函数（函数名一致，不加 weak），然后把文件加进 Keil 工程。
链接时会自动用你的版本代替 `app_stubs.c` 里的占位版本，**不需要改 `app_stubs.c`，也不需要改 `main.c`**。

### 成员1：传感器
```c
void     sensor_init(void);
void     sensor_sample(void);       // 调度器每 100 ms 调用一次：读 ADC + 移动平均
uint16_t sensor_get_ppm(void);      // 滤波后的 ppm
bool     sensor_baseline_ok(void);  // 上电自检：读数是否合理
```
- `sensor_sample()` 里不能长时间等待
- 如果用 ADC 中断更新数据，共享变量要加 `volatile`，读的时候关中断
- ppm 换算要和阈值对得上：150 ppm ≈ 1.0 V，350 ppm ≈ 2.3 V（线性：ppm ≈ 153.8 × V − 3.8）

### 成员2：执行器
```c
void actuator_init(void);               // 启动 TIM3 PWM，初始 1500 µs
void fan_set_pulse_us(uint16_t us);     // 只写 CCR1，越短越好（会在关中断时被调用）
void led_set(led_id_t led, bool on);    // LED_GREEN / LED_BLUE / LED_RED
void buzzer_set(bool on);
```
- 建议 TIM3：PSC = 109，ARR = 19999（110 MHz → 1 µs 一格，50 Hz），这样 `CCR1` 直接等于微秒数
- 建议关闭 TIM3 CH1 的 Output compare preload，急停写入才能立即生效

### 成员3：中断与串口
```c
void comms_init(void);
void comms_poll(void);   // 主循环每轮调用，处理收到的命令
void comms_send_telemetry(uint32_t time_ms, const char *state,
                          uint16_t ppm, uint8_t fan_pct, uint8_t fault);
void comms_send_alert(const char *msg);   // msg 是临时缓冲区，异步发送要先拷贝
```
两个共享标志已经在 `fsm.c` 里定义好，只需要写入：
```c
// EXTI13 急停回调里，按这个顺序：
__HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_1, 1500);   // 先立刻停风扇
g_estop_latched = 1;                                   // 再通知状态机

// 串口解析到 "RESET\r\n" 时：
g_reset_request = 1;
```
- 遥测格式：`[TIME_MS,STATE,GAS_PPM,FAN_SPEED_PCT,FAULT_FLAG]\r\n`
- 发送尽量用 `HAL_UART_Transmit_IT` / `_DMA` + 发送缓冲区，避免阻塞主循环
- ⚠️ 这块板子 USB 虚拟串口接的是 **LPUART1（PG7/PG8）**，不是 PDF 写的 USART3（PD8/PD9），详见 `docs/peripheral_config.md`

## 状态转换表

| 当前状态 | 事件 / 条件 | 下一个状态 |
|---|---|---|
| 任意（FAULT 除外） | 急停 `g_estop_latched` | EMERGENCY_FAULT（FAULT=1） |
| INIT | 满 1000 ms 且自检通过 | 按 ppm 进入 NORMAL / WARNING / CRITICAL |
| INIT | 满 1000 ms 且自检失败 | EMERGENCY_FAULT（FAULT=2） |
| NORMAL | ppm > 350 | CRITICAL |
| NORMAL | ppm ≥ 150 | WARNING |
| WARNING | ppm > 350 | CRITICAL |
| WARNING | ppm < 120 | NORMAL |
| CRITICAL | ppm < 320 | WARNING |
| EMERGENCY_FAULT | 收到 UART `RESET` | INIT |
| 非法状态值 | — | EMERGENCY_FAULT（FAULT=3） |

**需要组里确认的设计决定**（PDF 没写）：
- CRITICAL→WARNING 的迟滞门槛 320 ppm
- RESET 后回到 INIT 重新自检
- WARNING 短响 100 ms
- FAULT 状态下蜂鸣器静音
- "x Hz 闪烁"按每秒 x 个完整亮灭周期理解

## 在电脑上跑逻辑测试

```bash
cc -std=c99 -Wall -Wextra -DHOST_TEST -IInc Src/fsm.c Src/app.c test/host_sim.c -o host_sim && ./host_sim
```
9 个场景：上电自检、遥测周期、WARNING/CRITICAL 进出与迟滞、闪灯频率、急停、RESET 恢复、自检失败、`HAL_GetTick()` 溢出。
