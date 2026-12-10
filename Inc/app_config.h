/**
 * app_config.h — 所有阈值、周期、脉宽集中在这里
 * 负责人：成员4（FSM 与系统整合）
 *
 * 答辩现场改代码挑战（改阈值 / 改时间 / 改 PWM）只需要改这个文件。
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* ===================== 任务周期 (ms) ===================== */
#define SENSOR_PERIOD_MS        100u    /* ADC 采样 10 Hz              */
#define TELEMETRY_PERIOD_MS     500u    /* UART 遥测每 500 ms          */

/* ===================== INIT 自检 ===================== */
#define INIT_SPIN_MS            1000u   /* 上电低速转 1 s 后判断状态    */

/* ============ LED / 蜂鸣器节奏 ============
 * 翻转间隔 = 1000 / (2 × 频率)，一个完整亮灭周期 = 2 次翻转 */
#define WARN_LED_TOGGLE_MS      250u    /* 蓝灯 2 Hz                   */
#define CRIT_BLINK_TOGGLE_MS    100u    /* 红灯 + 警报 5 Hz            */
#define FAULT_LED_TOGGLE_MS     125u    /* 红蓝交替 4 Hz               */
#define WARN_CHIRP_PERIOD_MS    2000u   /* WARNING 每 2 s 响一次       */
#define WARN_CHIRP_ON_MS        100u    /* 每次响多久（PDF 未规定，自定）*/

/* ===================== 气体阈值 (ppm) ===================== */
#define PPM_WARN_ENTER          150u    /* ppm >= 150 → WARNING        */
#define PPM_WARN_EXIT           120u    /* ppm <  120 → 回 NORMAL（迟滞）*/
#define PPM_CRIT_ENTER          350u    /* ppm >  350 → CRITICAL       */
#define PPM_CRIT_EXIT           320u    /* ppm <  320 → 回 WARNING（迟滞，PDF 未规定，自定）*/

/* ===================== 风扇 PWM 脉宽 (µs) ===================== */
#define FAN_PULSE_STOP_US       1500u   /* 停止                        */
#define FAN_PULSE_INIT_US       1550u   /* 自检低速（slow crawl）      */
#define FAN_PULSE_WARN_US       1650u   /* 40%                         */
#define FAN_PULSE_CRIT_US       2000u   /* 100%                        */

/* 遥测中显示的风扇速度百分比（与上面脉宽一一对应） */
#define FAN_PCT_STOP            0u
#define FAN_PCT_INIT            10u
#define FAN_PCT_WARN            40u
#define FAN_PCT_CRIT            100u

#endif /* APP_CONFIG_H */
