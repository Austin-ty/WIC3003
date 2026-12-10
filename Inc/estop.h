/**
 * estop.h - Emergency stop on the blue USER button B1 (PC13, EXTI line 13)
 * Owner: Member 3 (EXTI & UART communication)
 *
 * The EXTI ISR (estop.c) stops the fan at once and sets g_estop_latched
 * (declared in app_interfaces.h, defined in fsm.c). These two helpers are
 * used by the UART console (comms.c).
 */
#ifndef ESTOP_H
#define ESTOP_H

#include <stdint.h>
#include <stdbool.h>

#define ESTOP_DEBOUNCE_MS   50u     /* edges closer than 50 ms are bounce   */

bool     estop_button_is_down(void);   /* true while B1 is physically pressed */
uint32_t estop_press_count(void);      /* presses since power-on (debounced)  */

/* For the FSM on a valid RESET (main loop only): clears g_estop_latched only
 * if the button is released and no edge was seen for ESTOP_DEBOUNCE_MS, with
 * interrupts off so no E-stop press can be lost. Returns true if cleared.   */
bool     estop_try_clear(void);

#endif /* ESTOP_H */
