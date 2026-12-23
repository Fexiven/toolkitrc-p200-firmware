#pragma once
#include <stdint.h>

struct measurement {
	int32_t vin, vout, iin, iout; /* mV, mA; 0 without calibration data */
	int32_t temp;                 /* 0.1 C */
};
extern struct measurement m;
extern int32_t iout_zero; /* drift of the output current reading, mA */

enum { I_IN, I_OUT, V_IN, V_OUT, TEMP, UNKNOWN_PB1 }; /* ADC columns */
extern volatile uint16_t adc_buf[8][6];               /* last eight rounds */

void adc_init(void);
void adc_stop(void);          /* stop writing to memory */
int adc_running(void);        /* call every millisecond; 0 if no new readings arrive */
void measure(void);           /* update m, every millisecond; for display, not for regulation */
int calibrated(void);         /* factory calibration present */
int32_t adc_sum8(int col);    /* sum of 8 samples, about 1 ms */
int32_t scaled(int col, int32_t sum);
int32_t adc_limit(int col, int32_t value);
int32_t ntc_temp(int32_t sum);
