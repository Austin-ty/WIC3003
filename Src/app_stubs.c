/**
 * app_stubs.c — 占位实现（弱符号）
 * 负责人：成员4（FSM 与系统整合）
 *
 * 作用：其他成员的模块还没写完时，工程也能编译、烧录、跑状态机。
 * 某个成员在自己的 .c 里写了同名函数（普通的强符号）后，链接器自动用他的版本，
 * 这里的空实现被忽略，不需要删这个文件。
 */
#include "app_interfaces.h"
#include "stm32l5xx.h"   /* CMSIS 的 __WEAK */

/* ---------- 成员2 ---------- */
__WEAK void actuator_init(void)                    { }
__WEAK void fan_set_pulse_us(uint16_t pulse_us)    { (void)pulse_us; }
__WEAK void led_set(led_id_t led, bool on)         { (void)led; (void)on; }
__WEAK void buzzer_set(bool on)                    { (void)on; }
