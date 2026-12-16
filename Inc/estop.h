#ifndef WIC3003_ESTOP_H
#define WIC3003_ESTOP_H

#include <stdbool.h>
#include <stdint.h>

void estop_init(void);
bool estop_button_is_down(void);
uint32_t estop_press_count(void);

#endif
