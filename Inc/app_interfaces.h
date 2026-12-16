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

/* 直接读取急停按键和按下边沿的 EXTI 挂起位。两者之一有效即返回 true。
 * 在中断屏蔽期间调用，只读寄存器，不等待、不清标志。 */
bool     estop_is_active(void);

#endif /* APP_INTERFACES_H */
