/**
 * app_interfaces.h — 四个成员之间的接口约定
 * 负责人：成员4（FSM 与系统整合）
 *
 * FSM 只调用这里声明的函数，不直接碰 HAL / 寄存器。
 * 每个成员在自己的 .c 文件里实现自己那一部分；
 * 还没写完之前，app_stubs.c 里的 __WEAK 空实现会顶上，整个工程照样能编译运行。
 */
#ifndef APP_INTERFACES_H
#define APP_INTERFACES_H

#include <stdint.h>
#include <stdbool.h>

/* ==================== 成员1：传感器采集与滤波 ==================== */
void     sensor_init(void);
void     sensor_sample(void);        /* 调度器每 100 ms 调用一次：读 ADC + 移动平均  */
uint16_t sensor_get_ppm(void);       /* 返回滤波后的气体浓度 (ppm)                  */
bool     sensor_baseline_ok(void);   /* INIT 自检用：读数是否在合理范围（没接线/短路 → false）*/

/* ==================== 成员2：PWM 与执行器 ==================== */
typedef enum { LED_GREEN = 0, LED_BLUE, LED_RED } led_id_t;

void actuator_init(void);            /* 启动 TIM3 PWM，初始脉宽 1500 µs              */
void fan_set_pulse_us(uint16_t pulse_us); /* 只写 CCR，必须很短（会在临界区内被调用）*/
void led_set(led_id_t led, bool on);
void buzzer_set(bool on);

/* ==================== 成员3：EXTI 与 UART ==================== */
void comms_init(void);               /* 启动 UART 接收中断                           */
void comms_poll(void);               /* 主循环每轮调用，处理收到的字符，非阻塞        */
void comms_send_telemetry(uint32_t time_ms, const char *state,
                          uint16_t ppm, uint8_t fan_pct, uint8_t fault);
void comms_send_alert(const char *msg); /* msg 是临时缓冲区：若用 IT/DMA 发送，必须先拷贝 */

/* ============ FSM 输入事件标志（ISR ↔ 主循环共享，必须 volatile）============
 * 变量定义在 fsm.c；由成员3的中断 / 串口代码写入。
 *
 * g_estop_latched：EXTI13 ISR 里  ① 直接把 TIM3->CCR1 写成 1500 µs 对应值（<1 µs 停风扇）
 *                                  ② g_estop_latched = 1;
 *                  只有 FSM 收到 RESET 后才清零。置 1 期间 FSM 不会再让风扇转。
 * g_reset_request：UART 解析到 "RESET\r\n" 时置 1；FSM 原子地读取并清零。
 */
extern volatile uint8_t g_estop_latched;
extern volatile uint8_t g_reset_request;

/* ==================== 临界区（要求第 6 项）==================== */
#ifdef HOST_TEST
  #define CRITICAL_ENTER()  ((void)0)
  #define CRITICAL_EXIT()   ((void)0)
#else
  #include "stm32l5xx.h"            /* 提供 CMSIS 的 __disable_irq / __enable_irq */
  #define CRITICAL_ENTER()  __disable_irq()
  #define CRITICAL_EXIT()   __enable_irq()
  /* 注意：只在主循环里使用。若在已关中断的上下文调用，EXIT 会错误地重新开中断。 */
#endif

#endif /* APP_INTERFACES_H */
