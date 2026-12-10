/**
 * fsm.c — 智能工业环境与温度安全监测系统 · 有限状态机
 * 负责人：成员4（FSM 与系统整合）
 *
 * 结构：
 *   enter_state()  —— 进入动作（entry action）：一次性设置风扇、LED、蜂鸣器，发送状态切换告警
 *   fsm_run()      —— 每轮主循环调用：先检查急停，再在 switch-case 里
 *                     ① 判断转换条件  ② 执行该状态的周期动作（闪灯、蜂鸣）
 *
 * 所有定时都是 (now - last >= INTERVAL)，没有任何 HAL_Delay / 忙等。
 */
#include <stdio.h>
#include "fsm.h"
#include "app_config.h"
#include "app_interfaces.h"

/* ============ FSM 输入事件标志：ISR 与主循环共享，必须 volatile ============ */
volatile uint8_t g_estop_latched = 0u;
volatile uint8_t g_reset_request = 0u;

/* ============ 状态机内部变量：只在主循环访问，不需要 volatile ============ */
static fsm_state_t s_state = STATE_COUNT;   /* STATE_COUNT = 尚未启动 */
static uint32_t    s_entry_ms;              /* 进入当前状态的时刻       */
static uint32_t    s_blink_ms;              /* 上一次 LED/警报翻转时刻   */
static bool        s_blink_phase;           /* 当前亮/灭相位            */
static uint32_t    s_chirp_ms;              /* WARNING：上一次短响开始时刻 */
static bool        s_chirp_on;
static uint8_t     s_fan_pct;
static uint8_t     s_fault;

static const char *const k_state_names[STATE_COUNT] = {
    "INIT", "NORMAL", "WARNING", "CRITICAL", "EMERGENCY_FAULT"
};

/* -------------------------------------------------------------------------- */
/*                                 辅助函数                                    */
/* -------------------------------------------------------------------------- */

/* 设置风扇的唯一入口。
 * “检查急停标志 + 写 CCR” 放在同一个临界区里：
 *   - 如果急停 ISR 在检查之前触发 → 我们看到标志，写 1500 µs；
 *   - 如果在写之后触发 → ISR 自己会把 CCR 改回 1500 µs。
 * 因此不存在“ISR 刚停了风扇，主循环又把它打开”的竞争窗口。 */
static void fan_apply(uint16_t pulse_us, uint8_t pct)
{
    CRITICAL_ENTER();
    if (g_estop_latched != 0u) {
        pulse_us = FAN_PULSE_STOP_US;
        pct      = FAN_PCT_STOP;
    }
    fan_set_pulse_us(pulse_us);
    CRITICAL_EXIT();
    s_fan_pct = pct;
}

/* 原子地“读取并清零”RESET 请求。
 * 如果不关中断：读到 0 之后、清零之前 UART 中断写入 1 → 这次请求会被吞掉。 */
static bool take_reset_request(void)
{
    bool requested;
    CRITICAL_ENTER();
    requested       = (g_reset_request != 0u);
    g_reset_request = 0u;
    CRITICAL_EXIT();
    return requested;
}

static void all_indicators_off(void)
{
    led_set(LED_GREEN, false);
    led_set(LED_BLUE,  false);
    led_set(LED_RED,   false);
    buzzer_set(false);
}

/* 非阻塞节拍：到时间就翻转相位并返回 true。
 * uint32_t 无符号减法在 HAL_GetTick() 溢出（约 49.7 天）时依然正确。 */
static bool blink_due(uint32_t now, uint32_t interval_ms)
{
    if ((now - s_blink_ms) >= interval_ms) {
        s_blink_ms    = now;
        s_blink_phase = !s_blink_phase;
        return true;
    }
    return false;
}

/* INIT 结束时的初始判断：此时还没有“上一个状态”，所以不用迟滞 */
static fsm_state_t zone_without_hysteresis(uint16_t ppm)
{
    if (ppm > PPM_CRIT_ENTER)  { return STATE_CRITICAL; }
    if (ppm >= PPM_WARN_ENTER) { return STATE_WARNING;  }
    return STATE_NORMAL;
}

/* -------------------------------------------------------------------------- */
/*                          进入动作（entry actions）                           */
/* -------------------------------------------------------------------------- */
static void enter_state(fsm_state_t next, uint32_t now)
{
    char        msg[48];
    fsm_state_t prev = s_state;

    s_state       = next;
    s_entry_ms    = now;
    s_blink_ms    = now;
    s_blink_phase = true;      /* 进入时第一相为“亮” */
    s_chirp_ms    = now;
    s_chirp_on    = false;
    all_indicators_off();

    switch (next) {
    case STATE_INIT:
        s_fault = FAULT_NONE;
        fan_apply(FAN_PULSE_INIT_US, FAN_PCT_INIT);
        break;

    case STATE_NORMAL:
        fan_apply(FAN_PULSE_STOP_US, FAN_PCT_STOP);
        led_set(LED_GREEN, true);                    /* 绿灯常亮 */
        break;

    case STATE_WARNING:
        fan_apply(FAN_PULSE_WARN_US, FAN_PCT_WARN);
        led_set(LED_BLUE, true);
        buzzer_set(true);                            /* 进入时先短响一声 */
        s_chirp_on = true;
        break;

    case STATE_CRITICAL:
        fan_apply(FAN_PULSE_CRIT_US, FAN_PCT_CRIT);
        led_set(LED_RED, true);
        buzzer_set(true);
        break;

    case STATE_EMERGENCY_FAULT:
    default:                                         /* 非法目标状态也一律进 FAULT */
        s_state = STATE_EMERGENCY_FAULT;
        fan_apply(FAN_PULSE_STOP_US, FAN_PCT_STOP);
        led_set(LED_RED, true);                      /* 红亮蓝灭，之后交替 */
        break;
    }

    (void)snprintf(msg, sizeof msg, "[ALERT] %s -> %s",
                   fsm_state_name(prev), fsm_state_name(s_state));
    comms_send_alert(msg);
}

/* -------------------------------------------------------------------------- */
/*                                  公共接口                                   */
/* -------------------------------------------------------------------------- */
void fsm_init(uint32_t now_ms)
{
    s_state = STATE_COUNT;
    s_fault = FAULT_NONE;
    enter_state(STATE_INIT, now_ms);
}

void fsm_run(uint32_t now)
{
    /* 每轮都取走 RESET 请求：非 FAULT 状态下收到的 RESET 直接丢弃，
     * 避免一条旧的 RESET 在之后的急停发生时立刻把故障清掉。 */
    bool     reset_req = take_reset_request();
    uint16_t ppm;

    /* ---- 最高优先级：急停。任何状态都能进入 FAULT ---- */
    if ((g_estop_latched != 0u) && (s_state != STATE_EMERGENCY_FAULT)) {
        s_fault = FAULT_ESTOP;
        enter_state(STATE_EMERGENCY_FAULT, now);
        return;
    }

    ppm = sensor_get_ppm();

    switch (s_state) {

    case STATE_INIT:
        /* 风扇低速转满 1 s，同时滤波器已经积累了 10 个样本 */
        if ((now - s_entry_ms) >= INIT_SPIN_MS) {
            if (!sensor_baseline_ok()) {
                s_fault = FAULT_SENSOR;
                enter_state(STATE_EMERGENCY_FAULT, now);
            } else {
                enter_state(zone_without_hysteresis(ppm), now);
            }
        }
        break;

    case STATE_NORMAL:
        if (ppm > PPM_CRIT_ENTER) {
            enter_state(STATE_CRITICAL, now);
        } else if (ppm >= PPM_WARN_ENTER) {
            enter_state(STATE_WARNING, now);
        }
        /* 绿灯常亮、风扇停：进入动作已设置好，这里无周期动作 */
        break;

    case STATE_WARNING:
        if (ppm > PPM_CRIT_ENTER) { enter_state(STATE_CRITICAL, now); break; }
        if (ppm < PPM_WARN_EXIT)  { enter_state(STATE_NORMAL,   now); break; }  /* 迟滞 */

        if (blink_due(now, WARN_LED_TOGGLE_MS)) {                /* 蓝灯 2 Hz */
            led_set(LED_BLUE, s_blink_phase);
        }
        if (!s_chirp_on && ((now - s_chirp_ms) >= WARN_CHIRP_PERIOD_MS)) {
            s_chirp_ms = now;                                    /* 每 2 s 开始一次短响 */
            s_chirp_on = true;
            buzzer_set(true);
        } else if (s_chirp_on && ((now - s_chirp_ms) >= WARN_CHIRP_ON_MS)) {
            s_chirp_on = false;                                  /* 短响结束 */
            buzzer_set(false);
        }
        break;

    case STATE_CRITICAL:
        if (ppm < PPM_CRIT_EXIT) { enter_state(STATE_WARNING, now); break; }    /* 迟滞 */

        if (blink_due(now, CRIT_BLINK_TOGGLE_MS)) {              /* 红灯 + 警报 5 Hz */
            led_set(LED_RED, s_blink_phase);
            buzzer_set(s_blink_phase);
        }
        break;

    case STATE_EMERGENCY_FAULT:
        if (reset_req) {
            g_estop_latched = 0u;   /* 单字节写在 Cortex-M33 上本身是原子的 */
            enter_state(STATE_INIT, now);                        /* 复位后重新自检 */
            break;
        }
        if (blink_due(now, FAULT_LED_TOGGLE_MS)) {               /* 红蓝 4 Hz 交替 */
            led_set(LED_RED,  s_blink_phase);
            led_set(LED_BLUE, !s_blink_phase);
        }
        break;

    default:
        /* s_state 被意外改写（野指针、栈溢出等）→ 安全地困在 FAULT */
        s_fault = FAULT_INTERNAL;
        enter_state(STATE_EMERGENCY_FAULT, now);
        break;
    }
}

fsm_state_t fsm_get_state(void)   { return s_state; }
uint8_t     fsm_get_fan_pct(void) { return s_fan_pct; }
uint8_t     fsm_get_fault(void)   { return s_fault; }

const char *fsm_state_name(fsm_state_t s)
{
    return (s < STATE_COUNT) ? k_state_names[s] : "NONE";
}
