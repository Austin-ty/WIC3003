/* Member 2: NUCLEO-L552ZE-Q, SG90 continuous servo and active-high indicators. */
#include "main.h"
#include "app_config.h"
#include "app_interfaces.h"
#include "stm32l5xx_ll_tim.h"

#define FAN_PIN    GPIO_PIN_6  /* PA6, AF2 TIM3_CH1 */
#define GREEN_PIN  GPIO_PIN_7  /* PC7, LD1 */
#define BLUE_PIN   GPIO_PIN_7  /* PB7, LD2 */
#define RED_PIN    GPIO_PIN_9  /* PA9, LD3 */
#define BUZZER_PIN GPIO_PIN_3  /* PB3, NPN base resistor; use SWD without SWO */

static void init_indicators(void)
{
    GPIO_InitTypeDef pin = {0};

    /* Drive the output latches low before switching the pins to output mode. */
    HAL_GPIO_WritePin(GPIOA, RED_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOB, BLUE_PIN | BUZZER_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOC, GREEN_PIN, GPIO_PIN_RESET);

    pin.Mode = GPIO_MODE_OUTPUT_PP;
    pin.Pull = GPIO_NOPULL;
    pin.Speed = GPIO_SPEED_FREQ_LOW;
    pin.Pin = RED_PIN;
    HAL_GPIO_Init(GPIOA, &pin);
    pin.Pin = BLUE_PIN | BUZZER_PIN;
    HAL_GPIO_Init(GPIOB, &pin);
    pin.Pin = GREEN_PIN;
    HAL_GPIO_Init(GPIOC, &pin);
}

void actuator_init(void)
{
    GPIO_InitTypeDef pin = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    init_indicators();

    __HAL_RCC_TIM3_CLK_ENABLE();
    __HAL_RCC_TIM3_FORCE_RESET();
    __HAL_RCC_TIM3_RELEASE_RESET();

    /* APB1 timer clock = 110 MHz. Member 3 also writes CCR1 in microseconds. */
    LL_TIM_SetPrescaler(TIM3, 109u);
    LL_TIM_SetAutoReload(TIM3, 19999u);  /* 20000 us per frame = 50 Hz */
    LL_TIM_OC_SetMode(TIM3, LL_TIM_CHANNEL_CH1, LL_TIM_OCMODE_PWM1);
    LL_TIM_OC_DisablePreload(TIM3, LL_TIM_CHANNEL_CH1);
    fan_set_pulse_us(FAN_PULSE_STOP_US);
    LL_TIM_GenerateEvent_UPDATE(TIM3);  /* latch the prescaler before the first frame */
    LL_TIM_ClearFlag_UPDATE(TIM3);

    pin.Pin = FAN_PIN;
    pin.Mode = GPIO_MODE_AF_PP;
    pin.Pull = GPIO_NOPULL;
    pin.Speed = GPIO_SPEED_FREQ_LOW;
    pin.Alternate = GPIO_AF2_TIM3;
    HAL_GPIO_Init(GPIOA, &pin);

    LL_TIM_CC_EnableChannel(TIM3, LL_TIM_CHANNEL_CH1);
    LL_TIM_EnableCounter(TIM3);
}

void fan_set_pulse_us(uint16_t pulse_us)
{
    /* The FSM holds its E-stop critical section across this single write. */
    TIM3->CCR1 = pulse_us;
}

void led_set(led_id_t led, bool on)
{
    GPIO_PinState level = on ? GPIO_PIN_SET : GPIO_PIN_RESET;
    switch (led) {
    case LED_GREEN: HAL_GPIO_WritePin(GPIOC, GREEN_PIN, level); break;
    case LED_BLUE:  HAL_GPIO_WritePin(GPIOB, BLUE_PIN, level);  break;
    case LED_RED:   HAL_GPIO_WritePin(GPIOA, RED_PIN, level);   break;
    }
}

void buzzer_set(bool on)
{
    HAL_GPIO_WritePin(GPIOB, BUZZER_PIN, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}
