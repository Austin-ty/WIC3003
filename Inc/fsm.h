/**
 * fsm.h — 有限状态机
 * 负责人：成员4（FSM 与系统整合）
 */
#ifndef FSM_H
#define FSM_H

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    STATE_INIT = 0,
    STATE_NORMAL,
    STATE_WARNING,
    STATE_CRITICAL,
    STATE_EMERGENCY_FAULT,
    STATE_COUNT              /* 状态数量；也用来表示“尚未启动” */
} fsm_state_t;

typedef enum {
    FAULT_NONE     = 0,
    FAULT_ESTOP    = 1,      /* 急停按钮                         */
    FAULT_SENSOR   = 2,      /* ADC 尚未产生有效读数或采样失败     */
    FAULT_INTERNAL = 3       /* 状态变量出现非法值（防御性处理）   */
} fault_code_t;

void        fsm_init(uint32_t now_ms);   /* 进入 STATE_INIT                    */
void        fsm_run(uint32_t now_ms, uint32_t gas_millippm, bool sensor_valid);

/* EXTI 停止 PWM 后报告一次按下。每次按下均撤销待处理的 RESET。 */
void        fsm_notify_estop(void);
/* UART 收到一条完整 RESET 指令后调用。 */
bool        fsm_request_reset(void);
bool        fsm_estop_is_latched(void);

fsm_state_t fsm_get_state(void);
const char *fsm_state_name(fsm_state_t s);
uint8_t     fsm_get_fan_pct(void);
uint8_t     fsm_get_fault(void);

#endif /* FSM_H */
