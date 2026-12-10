/**
 * estop.c - Emergency stop: blue USER button B1 on PC13, EXTI line 13
 * Owner: Member 3 (EXTI & UART communication)
 *
 * B1 is active-HIGH on the Nucleo-144 board (it has its own pull-down), so a
 * press is a RISING edge. On EVERY rising edge the ISR makes the plant safe:
 *   1. fan PWM -> 1.50 ms stop pulse, effective immediately
 *   2. g_estop_latched = 1 -> the FSM enters EMERGENCY_FAULT in the main loop
 *      and keeps the fan stopped until a valid RESET
 * Debouncing never delays or skips these two steps (repeating them on a
 * contact bounce is harmless). It is only used to count one press once, and
 * to stop a RESET from clearing the latch while the contacts may still bounce.
 * LEDs, buzzer and the UART alert are handled later by the FSM, so the ISR
 * stays a few dozen instructions long (ISR golden rule).
 */
#include "main.h"
#include "app_config.h"        /* FAN_PULSE_STOP_US                         */
#include "app_interfaces.h"    /* g_estop_latched, CRITICAL_ENTER/EXIT      */
#include "estop.h"

#define ESTOP_GPIO_PORT   GPIOC
#define ESTOP_GPIO_PIN    GPIO_PIN_13

/* Written by the ISR, read by the main loop -> volatile.
 * s_last_edge_ms starts one debounce window "in the past", so the very first
 * edge after power-on is counted as a press.                               */
static volatile uint32_t s_last_edge_ms = 0u - ESTOP_DEBOUNCE_MS;
static volatile uint32_t s_press_count  = 0u;

/* Stop the fan NOW. TIM3 CCR1 is normally preloaded: a new value is only used
 * from the next 20 ms PWM frame. Clearing OC1PE for this single write makes it
 * act at once (a pulse that is already longer than 1.50 ms ends immediately).
 * The previous CCMR1 value (Member 2's PWM setting) is restored afterwards.
 * Assumes the agreed TIM3 set-up: 1 tick = 1 us (PSC = 109 at 110 MHz).    */
static void estop_cut_fan_now(void)
{
    uint32_t ccmr1 = TIM3->CCMR1;

    TIM3->CCMR1 = ccmr1 & ~TIM_CCMR1_OC1PE;  /* 1. bypass the preload       */
    TIM3->CCR1  = FAN_PULSE_STOP_US;         /* 2. 1500 us = 0 rpm, now     */
    TIM3->CCMR1 = ccmr1;                     /* 3. restore Member 2's mode  */
}

/* Called by HAL_GPIO_EXTI_IRQHandler() from EXTI13_IRQHandler(). The HAL has
 * ALREADY cleared the pending bit (EXTI->RPR1, write-1-to-clear); without that
 * the CPU would re-enter this ISR forever (interrupt storm).                */
void HAL_GPIO_EXTI_Rising_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == ESTOP_GPIO_PIN) {
        uint32_t now;

        estop_cut_fan_now();             /* 1. make the plant safe first     */
        g_estop_latched = 1u;            /* 2. tell the FSM (main loop)      */

        /* 3. statistics only: an edge after >= 50 ms of quiet is a new
         *    press; edges closer together are contact bounce of the same one */
        now = HAL_GetTick();
        if ((now - s_last_edge_ms) >= ESTOP_DEBOUNCE_MS) {
            s_press_count++;
        }
        s_last_edge_ms = now;
    }
}

bool estop_button_is_down(void)
{
    return (HAL_GPIO_ReadPin(ESTOP_GPIO_PORT, ESTOP_GPIO_PIN) == GPIO_PIN_SET);
}

uint32_t estop_press_count(void)
{
    return s_press_count;    /* aligned 32-bit read: one LDR, cannot tear   */
}

/* Race this prevents: RESET is accepted, then B1 is pressed a few us before
 * the FSM writes g_estop_latched = 0 -> the ISR sets the latch, the FSM
 * clears it at once, and the press is lost. Here the check and the clear run
 * with interrupts off, so the ISR runs either before (button down or an edge
 * just seen: no clear) or after (it sets the latch again).
 * The 50 ms rule covers contact bounce: the pin can read "up" for a moment
 * while the contacts bounce.                                                */
bool estop_try_clear(void)
{
    bool cleared = false;

    CRITICAL_ENTER();                            /* main loop only          */
    if (!estop_button_is_down() &&
        ((HAL_GetTick() - s_last_edge_ms) >= ESTOP_DEBOUNCE_MS)) {
        g_estop_latched = 0u;
        cleared = true;
    }
    CRITICAL_EXIT();
    return cleared;
}
