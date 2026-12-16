/**
 * app.c — 非阻塞任务调度器（superloop）
 * 负责人：成员4（FSM 与系统整合）
 *
 * 任务表：
 *   任务              周期        负责模块
 *   Sensor_Update     每轮        成员1（内部触发 10 Hz ADC 采样）
 *   comms_poll        每轮        成员3（处理串口命令）
 *   fsm_run           每轮        成员4（状态机，内部再做 LED/蜂鸣节拍）
 *   telemetry         500 ms      成员3 负责发送，成员4 负责组织数据
 *
 * 每个周期任务都用：if (now - last >= PERIOD) { last = now; ... }
 */
#include "app.h"
#include "app_config.h"
#include "app_interfaces.h"
#include "estop.h"
#include "fsm.h"
#include "sensor.h"

#ifdef HOST_TEST
uint32_t HAL_GetTick(void);    /* 电脑上的模拟测试提供假的 tick */
#else
#include "main.h"              /* HAL_GetTick() */
#endif

static uint32_t s_last_telemetry_ms;

void app_init(void)
{
    uint32_t now;

    actuator_init();           /* 先让 PWM 输出 1500 µs，保证上电风扇不乱转 */
    Sensor_Init();
    estop_init();
    comms_init();

    now                 = HAL_GetTick();
    s_last_telemetry_ms = now;
    fsm_init(now);
}

void app_loop(void)
{
    uint32_t now = HAL_GetTick();

    /* 每轮处理 ADC 完成事件和超时，采样周期由传感器模块控制。 */
    Sensor_Update(now);
    SensorReading reading = Sensor_GetReading();

    /* 任务2：处理串口收到的命令（RESET 通过 fsm_request_reset 提交） */
    comms_poll();

    /* 任务3：状态机 */
    fsm_run(now, reading.gas_millippm, reading.valid);

    /* 任务4：500 ms 遥测  [TIME_MS, STATE, GAS_PPM, FAN_SPEED_PCT, FAULT_FLAG] */
    if ((now - s_last_telemetry_ms) >= TELEMETRY_PERIOD_MS) {
        fsm_state_t st = fsm_get_state();
        uint16_t ppm = reading.valid ? (uint16_t)(reading.gas_millippm / MILLIPPM_PER_PPM) : 0u;

        s_last_telemetry_ms = now;
        comms_send_telemetry(now, fsm_state_name(st), ppm,
                             fsm_get_fan_pct(), fsm_get_fault());
        if (st == STATE_CRITICAL) {
            comms_send_alert("!! URGENT: GAS CRITICAL - FULL EXHAUST !!");
        }
    }
}
