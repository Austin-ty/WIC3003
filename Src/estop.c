/* Member 3: PC13 emergency stop and debounced button diagnostics. */
#include "estop.h"
#include "app_config.h"
#include "app_interfaces.h"
#include "fsm.h"
#include "main.h"

#define ESTOP_PIN GPIO_PIN_13
#define ESTOP_RELEASE_MS 30u
#define ESTOP_PRESS_DEBOUNCE_MS 50u

static volatile bool s_release_seen;
static volatile uint32_t s_release_tick;
static volatile uint32_t s_last_press_tick;
static volatile uint32_t s_press_count;

static void stop_for_estop(void)
{
    s_release_seen = false;
    fan_set_pulse_us(FAN_PULSE_STOP_US);
    fsm_notify_estop();
}

void HAL_GPIO_EXTI_Rising_Callback(uint16_t pin)
{
    if (pin == ESTOP_PIN) {
        uint32_t now;

        stop_for_estop();
        now = HAL_GetTick();
        if ((now - s_last_press_tick) >= ESTOP_PRESS_DEBOUNCE_MS) {
            ++s_press_count;
        }
        s_last_press_tick = now;
    }
}

void HAL_GPIO_EXTI_Falling_Callback(uint16_t pin)
{
    if (pin == ESTOP_PIN) {
        s_release_tick = HAL_GetTick();
        s_release_seen = true;
    }
}

bool estop_is_active(void)
{
    return estop_button_is_down()
        || (__HAL_GPIO_EXTI_GET_RISING_IT(ESTOP_PIN) != 0u)
        || (__HAL_GPIO_EXTI_GET_FALLING_IT(ESTOP_PIN) != 0u)
        || !s_release_seen
        || ((HAL_GetTick() - s_release_tick) < ESTOP_RELEASE_MS);
}

bool estop_button_is_down(void)
{
    return HAL_GPIO_ReadPin(GPIOC, ESTOP_PIN) == GPIO_PIN_SET;
}

uint32_t estop_press_count(void)
{
    return s_press_count;
}

void estop_init(void)
{
    s_release_tick = HAL_GetTick();
    s_last_press_tick = s_release_tick - ESTOP_PRESS_DEBOUNCE_MS;
    s_release_seen = true;
    if (estop_button_is_down()) {
        stop_for_estop();
        s_press_count = 1u;
        s_last_press_tick = s_release_tick;
    }

    HAL_NVIC_SetPriority(EXTI13_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(EXTI13_IRQn);
}
