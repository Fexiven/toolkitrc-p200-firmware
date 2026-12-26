/* P200 open firmware: startup and main loop.
 *
 * Everything is polled from service(). The only interrupt is TIM1 update, enabled only
 * while the output is on. Flash is written only by update.c and settings.c, through
 * the checks in flash.h. */
#include "hw.h"
#include "commands.h"
#include "fan.h"
#include "lcd.h"
#include "measure.h"
#include "output.h"
#include "panel.h"
#include "settings.h"
#include "sound.h"
#include "ui.h"
#include "usb.h"
#include "usbc.h"

void service(void)
{
	int tick = 0;
	wdt_feed();
	usb_poll();
	if (SYST_CSR & (1u << 16)) {
		uptime_ms++;
		tick = 1;
		measure();
	}
	inputs_poll(tick);
	out_poll();
	sound_poll();
}

/* Like delay_ms, but keeps USB alive. */
void wait_ms(uint32_t ms)
{
	uint32_t t0 = uptime_ms;
	while (uptime_ms - t0 < ms)
		service();
}

static void __attribute__((noreturn, used)) start(void)
{
	extern uint32_t ld_sdata, ld_edata, ld_sidata, ld_sbss, ld_ebss;
	SYST_CSR = 0;
	adc_stop();
	for (int i = 0; i < 2; i++) {
		R32(0xE000E180 + 4 * i) = ~0u;
		R32(0xE000E280 + 4 * i) = ~0u;
	}
	SCB_VTOR = 0x08009000;
	for (uint32_t *d = &ld_sdata, *s = &ld_sidata; d < &ld_edata;)
		*d++ = *s++;
	for (volatile uint32_t *d = &ld_sbss; d < &ld_ebss;)
		*d++ = 0;
	wdt_feed();

	RCC_APB2ENR |= 0x021D; /* AFIO, GPIOA-C, ADC1 */
	RCC_APB2RSTR |= 1u << 9;
	RCC_APB2RSTR &= ~(1u << 9);
	BSRR(GPIOC) = 1u << 15;
	pin_mode(GPIOC, 15, 0x8);
	clock_init();
	IWDG_KR = 0x5555;
	IWDG_PR = 6;
	IWDG_RLR = 0xFF;
	IWDG_KR = 0xAAAA;
	IWDG_KR = 0xCCCC; /* a hang resets the chip */

	set_power(1);
	pin_mode(GPIOA, 10, 0x2);
	AFIO_MAPR = 4u << 24 | 1u << 8; /* PB3 and PA14 are not debug pins; TIM2 channel 2 is on PB3 */
	backlight_init();
	BSRR(GPIOB) = 0xF0; /* pull-ups for the knobs and buttons */
	for (int p = 4; p < 8; p++)
		pin_mode(GPIOB, p, 0x8);
	BSRR(GPIOC) = 3u << 13;
	pin_mode(GPIOC, 13, 0x8);
	pin_mode(GPIOC, 14, 0x8);
	adc_init();
	out_init();
	fan_init();
	sound_init();
	usbc_init();
	settings_load();
	usb_start();

	int screen_on = 0;
	for (;;) {
		service();
		if (powered != screen_on) {
			screen_on = powered;
			if (screen_on) {
				sound_play(SOUND_POWER_ON);
				lcd_init();
				ui_init();
				backlight(setting[BRIGHTNESS]);
			}
		}
		fan_poll();
		usbc_poll();
		settings_poll();
		const char *line = usb_command();
		if (line) {
			command_run(line);
			usb_command_done();
		} else if (screen_on) {
			ui_update();
		}
	}
}

void __attribute__((naked, noreturn)) reset(void)
{
	__asm__("cpsid i\n ldr r0, =ld_estack\n msr msp, r0\n b start\n");
}
static void fault(void)
{
	TIM1_BDTR = 0; /* let go of the power stage */
	BRR(GPIOB) = 1u << 12;
	for (;;) /* the watchdog resets us */
		;
}

extern uint32_t ld_estack;
__attribute__((section(".vectors"), used)) static const void *const vectors[59] = {
	&ld_estack, reset, [2 ... 40] = fault, tim1_update_irq, [42 ... 58] = fault
};
