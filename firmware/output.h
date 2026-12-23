/* Regulated output: constant voltage with current and power limit. */
#pragma once
#include <stdint.h>

enum { LIMIT_CURRENT = 1, LIMIT_POWER };
extern uint8_t out_state;       /* 0 off, 1 starting, 2 regulating */
int out_is_on(void);            /* on and not being switched off */
extern uint8_t out_limit;       /* 0 holding the voltage, else what limits it */
extern uint32_t out_ms;         /* how long it has been on, also after switching off */
extern int32_t out_drive;       /* ideal output voltage of the switch pattern, mV */
extern const char *out_message; /* why it is off, 0 = switched off normally */

void out_init(void);
int32_t out_mwh(void);       /* delivered since it was switched on */
int out_on_ac(void);         /* running from the AC module */
int32_t out_max_power(void); /* mW, depends on the supply */
void out_start(int by_pc);
void out_off(void);              /* ramps down, then stops */
void out_stop(const char *why);  /* at once */
void out_poll(void);
void tim1_update_irq(void);
