/* Power button, knobs and buttons. */
#pragma once
#include <stdint.h>

extern uint8_t powered;       /* switched on */
extern int32_t knob_steps[2]; /* [0] knob A, [1] knob V; 4 steps per click */
extern uint8_t buttons;       /* bit 0 left, bit 1 right */
extern uint8_t digit;         /* that the knobs change: 0 = 0.01, 1 = 0.1, 2 = 1 */
extern uint8_t menu_open;
extern int menu_row;          /* selected setting */

void set_power(int on);
void inputs_poll(int tick); /* tick = a millisecond has passed */
