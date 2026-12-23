/* Fan on PB9, 25 kHz PWM from TIM4 channel 4. The speed glides, so it never jumps audibly. */
#include "hw.h"
#include "fan.h"
#include "measure.h"

enum { FULL = 2880, SLOW = FULL / 6 };      /* timer counts; SLOW is the lowest running speed */
enum { STOP = 360, START = 400, HOT = 600 }; /* 0.1 C; full speed at HOT */
enum { UP = FULL / 200, DOWN = FULL / 600 }; /* per 0.1 s: 20 s and 72 s for the whole range */

static int32_t speed = SLOW; /* turns slowly for two seconds at power-on */

void fan_init(void)
{
	RCC_APB1ENR |= 1u << 2;
	TIM4_CR1 = 0;
	TIM4_PSC = 0;
	TIM4_ARR = FULL - 1;
	TIM4_CCR4 = speed;
	TIM4_CCMR2 = 0x6800;
	TIM4_CCER = 0x1000;
	TIM4_CR1 = 0x81;
	pin_mode(GPIOB, 9, 0xB);
}

void fan_poll(void)
{
	static uint32_t next = 2000;
	if ((int32_t)(uptime_ms - next) < 0)
		return;
	next = uptime_ms + 100;

	/* 100 W count like 20 C more, so the fan is already running when the heat arrives */
	int32_t t = ntc_temp(adc_sum8(TEMP)) + m.vout * m.iout / 500000;
	int32_t target = SLOW + (t - STOP) * (FULL - SLOW) / (HOT - STOP);
	if (target > FULL)
		target = FULL;
	if (!speed) {
		speed = t > START ? SLOW : 0;
	} else if (speed < target) {
		speed = speed + UP < target ? speed + UP : target;
	} else {
		speed = speed - DOWN > target ? speed - DOWN : target;
		if (speed < SLOW)
			speed = t < STOP ? 0 : SLOW;
	}
	TIM4_CCR4 = speed;
}
