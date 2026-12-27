# 状态机模块与接口约定（成员4）

## 文件

| 文件 | 内容 |
|---|---|
| `Inc/app_config.h` | FSM 和遥测的阈值、周期及 PWM 脉宽 |
| `Inc/app_interfaces.h` | 执行器、串口和急停接口约定 |
| `Inc/sensor.h`、`Src/sensor.c` | 成员 1 的 ADC、四点滤波和浓度换算 |
| `Inc/fsm.h`、`Src/fsm.c` | 5 状态有限状态机（`typedef enum` + `switch-case`） |
| `Inc/app.h`、`Src/app.c` | 非阻塞调度器：`app_init()` / `app_loop()`，已接入 `main.c` |
| `Src/actuator.c` | 成员 2 的 TIM3 PWM、LED 和蜂鸣器 |
| `Src/estop.c`、`Src/comms.c` | 成员 3 的 PC13 急停、串口命令和遥测 |
| `test/host_sim.c` | 电脑上运行的逻辑测试（不加进 Keil 工程） |

Keil 工程的 **App FSM** 分组包含 `sensor.c`、`comms.c`、`app.c`、`fsm.c`、`actuator.c` 和 `estop.c`。

## 怎么接入你的模块

Keil 目标链接 `actuator.c` 中的实际执行器驱动。旧的 `app_stubs.c` 已从该目标移除。

### 成员1：传感器
```c
void          Sensor_Init(void);
void          Sensor_Update(uint32_t now_ms);
SensorReading Sensor_GetReading(void);
```
- `app_init()` 在 ADC 外设初始化后调用 `Sensor_Init()`。主循环每轮调用 `Sensor_Update(now)`，由传感器模块每 100 ms 触发转换。
- FSM 用 `gas_millippm` 比较阈值，遥测接口接收整数 ppm。电压换算见 [传感器说明](sensor.md)。
- `valid` 表示滤波已预热且采样正常。它用于 1 秒后的自检，也用于发现运行中的 ADC 故障。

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
成员 3 通过 `fsm.h` 提交急停和 RESET 事件。
```c
// 每个 EXTI13 按下边沿都先下发停止指令，再通知 FSM。
fan_set_pulse_us(FAN_PULSE_STOP_US);
fsm_notify_estop();

// RX 中断收到完整 RESET 行时提交。
fsm_request_reset();
```
- `estop_is_active()` 读取 PC13 电平、EXTI13 的边沿挂起位和松手计时。在短临界区中只做读取和比较。上升沿立即急停，下降沿开始计时，松开稳定 30 ms 后才能尝试 RESET。
- 已在 FAULT 时也要提交每次新的有效急停事件。新急停会撤销排队的 RESET。按住按钮时收到的 RESET 会立即丢弃，松开后要重发。
- 遥测格式：`[TIME_MS, STATE, GAS_PPM, FAN_SPEED_PCT, FAULT_FLAG]\r\n`
- LPUART1 中断组装有长度限制的命令。主循环输出 `HELP`、`STATUS` 和 `RESET` 的回复。遥测和告警先复制进缓冲区，再由 HAL 串口中断发送。
- 台架测试可在串口发送 `STATUS` 读取 ADC 原始码、滤波码及 TIM3 通道 1 的实际脉宽和周期寄存器值。当前配置每计数为 1 µs。
- ⚠️ 这块板子 USB 虚拟串口接的是 **LPUART1（PG7/PG8）**，不是 PDF 写的 USART3（PD8/PD9），详见 `docs/peripheral_config.md`

## 状态转换表

| 当前状态 | 事件 / 条件 | 下一个状态 |
|---|---|---|
| 任意（FAULT 除外） | 收到急停事件 | EMERGENCY_FAULT（FAULT=1） |
| INIT | 满 1000 ms 且自检通过 | 按 ppm 进入 NORMAL / WARNING / CRITICAL |
| INIT | 满 1000 ms 且自检失败 | EMERGENCY_FAULT（FAULT=2） |
| NORMAL | ppm > 350 | CRITICAL |
| NORMAL | ppm ≥ 150 | WARNING |
| WARNING | ppm > 350 | CRITICAL |
| WARNING | ppm < 120 | NORMAL |
| CRITICAL | ppm < 320 | WARNING |
| NORMAL / WARNING / CRITICAL | ADC 读数失效 | EMERGENCY_FAULT（FAULT=2） |
| EMERGENCY_FAULT | 接收和执行 RESET 时急停均已释放，无新急停，且执行时 ADC 有效 | INIT |
| EMERGENCY_FAULT | 急停仍按住、按下边沿待处理，或新急停撤销了 RESET | 保持 EMERGENCY_FAULT |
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
15 个场景覆盖上电自检、遥测周期、迟滞、闪灯频率、急停、RESET 恢复、自检失败、tick 回绕、毫 ppm 边界和运行中的 ADC 失效。急停回归还验证了按住收到 RESET、松手前的旧 RESET、再次按下及 EXTI 挂起边沿。
