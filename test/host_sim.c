/**
 * host_sim.c — 在电脑上（不用开发板）验证 FSM + 调度器逻辑
 * 负责人：成员4
 *
 * 编译运行（macOS / Linux）：
 *   cc -std=c99 -Wall -Wextra -DHOST_TEST -IInc \
 *      Src/fsm.c Src/app.c test/host_sim.c -o host_sim && ./host_sim
 *
 * 这里把其他成员的接口全部换成“假的”：ppm 由测试脚本设定，
 * 风扇脉宽 / LED / 蜂鸣器只记录下来，用来检查 FSM 的输出是否正确。
 */
#include <stdio.h>
#include "app.h"
#include "fsm.h"
#include "app_config.h"
#include "app_interfaces.h"
#include "sensor.h"

/* ---------------- 模拟环境 ---------------- */
static uint32_t g_now;
static uint32_t g_gas_millippm;
static bool     g_sensor_valid = true;
static bool     g_estop_pressed;
static bool     g_estop_irq_pending;
static uint16_t g_fan_us;
static bool     g_led[3];
static bool     g_buzzer;
static int      g_blue_edges, g_red_edges, g_buzzer_starts, g_telemetry_count;
static int      g_failures;

uint32_t HAL_GetTick(void)                 { return g_now; }
void     Sensor_Init(void)                 { }
void     Sensor_Update(uint32_t now_ms)     { (void)now_ms; }
SensorReading Sensor_GetReading(void)
{
    return (SensorReading){ .valid = g_sensor_valid, .gas_millippm = g_gas_millippm };
}
void     actuator_init(void)               { g_fan_us = FAN_PULSE_STOP_US; }
void     fan_set_pulse_us(uint16_t us)     { g_fan_us = us; }
void     led_set(led_id_t led, bool on)
{
    if (on != g_led[led]) {
        if (led == LED_BLUE) { g_blue_edges++; }
        if (led == LED_RED)  { g_red_edges++;  }
    }
    g_led[led] = on;
}
void buzzer_set(bool on)   { if (on && !g_buzzer) { g_buzzer_starts++; } g_buzzer = on; }
void estop_init(void)      { }
void comms_init(void)      { }
void comms_poll(void)      { }
bool estop_is_active(void) { return g_estop_pressed || g_estop_irq_pending; }
void comms_send_telemetry(uint32_t t, const char *s, uint16_t ppm, uint8_t pct, uint8_t f)
{
    (void)t; (void)s; (void)ppm; (void)pct; (void)f;
    g_telemetry_count++;
}
void comms_send_alert(const char *m)
{
    if (m[1] != '!') { printf("    t=%10u  %s\n", (unsigned)g_now, m); }  /* URGENT 包不打印，太多 */
}

/* 模拟成员3的代码 */
static void isr_estop(void)
{
    g_estop_pressed = true;
    fan_set_pulse_us(FAN_PULSE_STOP_US);
    fsm_notify_estop();
}
static void release_estop(void) { g_estop_pressed = false; }
static void uart_got_reset(void) { fsm_request_reset(); }

/* 主循环跑 ms 毫秒（每毫秒跑一轮） */
static void run_for(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i++) { app_loop(); g_now++; }
}

#define CHECK(cond, what) do { \
    if (cond) { printf("  [PASS] %s\n", what); } \
    else      { printf("  [FAIL] %s   (line %d)\n", what, __LINE__); g_failures++; } \
} while (0)

#define CHECK_STATE(st) CHECK(fsm_get_state() == (st), "state = " #st)

static void reset_counters(void)
{
    g_blue_edges = g_red_edges = g_buzzer_starts = g_telemetry_count = 0;
}

/* ---------------- 测试场景 ---------------- */
int main(void)
{
    puts("== 1. 上电自检 ==");
    g_gas_millippm = 50000u;
    app_init();
    run_for(500);
    CHECK_STATE(STATE_INIT);
    CHECK(g_fan_us == FAN_PULSE_INIT_US, "INIT: 风扇低速 1550 us");
    run_for(600);
    CHECK_STATE(STATE_NORMAL);
    CHECK(g_fan_us == FAN_PULSE_STOP_US, "NORMAL: 风扇停 1500 us");
    CHECK(g_led[LED_GREEN], "NORMAL: 绿灯亮");

    puts("== 2. 遥测周期 ==");
    reset_counters();
    run_for(5000);
    CHECK(g_telemetry_count == 10, "5 s 内发送 10 条遥测 (500 ms)");

    puts("== 3. WARNING 与迟滞 ==");
    g_gas_millippm = 160000u;
    run_for(1);
    CHECK_STATE(STATE_WARNING);
    CHECK(g_fan_us == FAN_PULSE_WARN_US, "WARNING: 风扇 1650 us");
    reset_counters();
    run_for(2000);
    CHECK(g_blue_edges == 8, "2 s 内蓝灯翻转 8 次 (2 Hz)");
    reset_counters();
    run_for(4000);
    CHECK(g_buzzer_starts == 2, "4 s 内短响 2 次 (每 2 s)");
    g_gas_millippm = 130000u;
    run_for(100);
    CHECK_STATE(STATE_WARNING);   /* 130 在 120~150 之间：保持 WARNING */
    g_gas_millippm = 110000u;
    run_for(1);
    CHECK_STATE(STATE_NORMAL);

    puts("== 4. CRITICAL 与迟滞 ==");
    g_gas_millippm = 400000u;
    run_for(1);
    CHECK_STATE(STATE_CRITICAL);
    CHECK(g_fan_us == FAN_PULSE_CRIT_US, "CRITICAL: 风扇 2000 us");
    reset_counters();
    run_for(1000);
    CHECK(g_red_edges == 10, "1 s 内红灯翻转 10 次 (5 Hz)");
    g_gas_millippm = 330000u;
    run_for(100);
    CHECK_STATE(STATE_CRITICAL);  /* 330 > 320：保持 CRITICAL */
    g_gas_millippm = 300000u;
    run_for(1);
    CHECK_STATE(STATE_WARNING);

    puts("== 5. 非 FAULT 状态下的 RESET 被丢弃 ==");
    uart_got_reset();
    run_for(10);
    isr_estop();
    run_for(1);
    release_estop();
    run_for(1);
    CHECK_STATE(STATE_EMERGENCY_FAULT);
    uart_got_reset();
    run_for(1001);
    CHECK_STATE(STATE_WARNING);

    puts("== 6. 急停 ==");
    g_gas_millippm = 400000u;
    run_for(1);
    CHECK_STATE(STATE_CRITICAL);
    isr_estop();
    CHECK(g_fan_us == FAN_PULSE_STOP_US, "ISR 立即停风扇");
    run_for(1);
    CHECK_STATE(STATE_EMERGENCY_FAULT);
    CHECK(fsm_get_fault() == FAULT_ESTOP, "FAULT_FLAG = 1 (E-Stop)");
    reset_counters();
    run_for(1000);
    CHECK_STATE(STATE_EMERGENCY_FAULT);  /* ppm 很高也不会离开 FAULT */
    CHECK(g_fan_us == FAN_PULSE_STOP_US, "FAULT 期间风扇一直停");
    CHECK(g_red_edges == 8 && g_blue_edges == 8, "1 s 内红蓝各翻转 8 次 (4 Hz)");
    CHECK(g_led[LED_RED] != g_led[LED_BLUE], "红蓝交替（不同时亮）");

    puts("== 7. UART RESET 恢复 ==");
    g_gas_millippm = 50000u;
    release_estop();
    uart_got_reset();
    run_for(1);
    CHECK_STATE(STATE_INIT);
    CHECK(g_fan_us == FAN_PULSE_INIT_US, "有效 RESET 解除锁存并开始自检");
    run_for(1001);
    CHECK_STATE(STATE_NORMAL);

    puts("== 8. 传感器自检失败 ==");
    isr_estop();
    run_for(1);
    release_estop();
    uart_got_reset();
    run_for(1);
    CHECK_STATE(STATE_INIT);
    g_sensor_valid = false;
    run_for(1001);
    CHECK_STATE(STATE_EMERGENCY_FAULT);
    CHECK(fsm_get_fault() == FAULT_SENSOR, "FAULT_FLAG = 2 (传感器)");
    uart_got_reset();
    run_for(1);
    CHECK_STATE(STATE_EMERGENCY_FAULT);
    g_sensor_valid = true;

    puts("== 9. HAL_GetTick 溢出（49.7 天后） ==");
    g_now = 0xFFFFFFFFu - 300u;     /* 离溢出还有 300 ms */
    g_gas_millippm = 50000u;
    app_init();
    run_for(900);                   /* 跨过 0xFFFFFFFF → 0 */
    CHECK_STATE(STATE_INIT);        /* 才过 900 ms，不能提前结束自检 */
    run_for(200);
    CHECK_STATE(STATE_NORMAL);
    reset_counters();
    run_for(5000);
    CHECK(g_telemetry_count == 10, "溢出后遥测周期仍是 500 ms");

    puts("== 10. 保留 ADC 小数精度的阈值判断 ==");
    g_gas_millippm = 149999u;
    run_for(1);
    CHECK_STATE(STATE_NORMAL);
    g_gas_millippm = 150000u;
    run_for(1);
    CHECK_STATE(STATE_WARNING);
    g_gas_millippm = 350000u;
    run_for(1);
    CHECK_STATE(STATE_WARNING);
    g_gas_millippm = 350001u;
    run_for(1);
    CHECK_STATE(STATE_CRITICAL);
    g_gas_millippm = 320000u;
    run_for(1);
    CHECK_STATE(STATE_CRITICAL);
    g_gas_millippm = 319999u;
    run_for(1);
    CHECK_STATE(STATE_WARNING);
    g_gas_millippm = 120000u;
    run_for(1);
    CHECK_STATE(STATE_WARNING);
    g_gas_millippm = 119999u;
    run_for(1);
    CHECK_STATE(STATE_NORMAL);

    puts("== 11. 运行中 ADC 失效 ==");
    g_gas_millippm = 400000u;
    run_for(1);
    CHECK_STATE(STATE_CRITICAL);
    g_sensor_valid = false;
    run_for(1);
    CHECK_STATE(STATE_EMERGENCY_FAULT);
    CHECK(fsm_get_fault() == FAULT_SENSOR && g_fan_us == FAN_PULSE_STOP_US,
          "ADC 失效时锁定故障并停风扇");

    puts("== 12. 急停保持按下时拒绝 RESET ==");
    g_sensor_valid = true;
    g_gas_millippm = 50000u;
    uart_got_reset();
    run_for(1001);
    CHECK_STATE(STATE_NORMAL);
    isr_estop();
    run_for(1);
    uart_got_reset();
    run_for(1);
    CHECK(fsm_get_state() == STATE_EMERGENCY_FAULT && g_fan_us == FAN_PULSE_STOP_US,
          "急停仍按住时，RESET 不能退出故障或启动风扇");
    release_estop();
    run_for(1);
    CHECK_STATE(STATE_EMERGENCY_FAULT);

    puts("== 13. RESET 待处理时再次按下急停 ==");
    isr_estop();
    run_for(1);
    release_estop();
    uart_got_reset();
    isr_estop();
    release_estop();
    run_for(1);
    CHECK(fsm_get_state() == STATE_EMERGENCY_FAULT && g_fan_us == FAN_PULSE_STOP_US,
          "新急停使待处理 RESET 失效，即使按钮已松开");

    puts("== 14. 按住时收到的 RESET 不能延迟到松开后执行 ==");
    isr_estop();
    run_for(1);
    uart_got_reset();
    release_estop();
    run_for(1);
    CHECK(fsm_get_state() == STATE_EMERGENCY_FAULT && g_fan_us == FAN_PULSE_STOP_US,
          "松开按钮不能执行先前收到的 RESET");
    uart_got_reset();
    run_for(1);
    CHECK_STATE(STATE_INIT);

    puts("== 15. RESET 执行前 EXTI 按下边沿已挂起 ==");
    isr_estop();
    run_for(1);
    release_estop();
    uart_got_reset();
    g_estop_irq_pending = true;
    run_for(1);
    CHECK(fsm_get_state() == STATE_EMERGENCY_FAULT && g_fan_us == FAN_PULSE_STOP_US,
          "等待服务的按下边沿也会阻止退出 FAULT");
    g_estop_irq_pending = false;
    isr_estop();
    release_estop();
    run_for(1);
    CHECK_STATE(STATE_EMERGENCY_FAULT);

    printf("\n%s (%d failure%s)\n", g_failures ? "SOME TESTS FAILED" : "ALL TESTS PASSED",
           g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
