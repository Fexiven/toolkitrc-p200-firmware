#include "hw.h"
#include "lcd.h"
#include "output.h"
#include "panel.h"
#include "settings.h"
#include "sound.h"

/* ---- power button: PC15, high while pressed. Each press toggles. ----
 * PA10 holds the main supply. While off with USB connected, the chip keeps running with a
 * dark screen. */
uint8_t powered;

void set_power(int on)
{
	powered = on;
	if (on) {
		BSRR(GPIOA) = 1u << 10;
	} else {
		out_stop(0);
		backlight(0);
		sound_play(SOUND_POWER_OFF);
	}
}

static void power_poll(void) /* every millisecond */
{
	static uint8_t held = 1, ms; /* a button held at power-on does nothing until released */
	if (!powered && !sound_playing())
		BRR(GPIOA) = 1u << 10;
	int pressed = (IDR(GPIOC) >> 15) & 1;
	ms = pressed != held ? ms + 1 : 0;
	if (ms < 30)
		return;
	ms = 0;
	held = pressed;
	if (held)
		set_power(!powered);
}

/* Knobs: PB4/PB5 and PB6/PB7. Buttons: PC13, PC14. All active low with pull-ups. */
int32_t knob_steps[2];
uint8_t buttons = 3;

uint8_t digit;
uint8_t menu_open;
int menu_row = FIRST_IN_MENU;

/* Main screen: knob A sets the current, knob V the voltage. One click changes the
 * underlined digit, or the next higher one when turned fast, but never more than 1 V or 1 A.
 * Menu: knob A selects, knob V changes. While switched off, clicks are dropped. */
static void knobs_apply(void)
{
	static int32_t used[2];
	static uint32_t last_click[2];
	static const uint8_t factor[] = { 1, 10, 100, 100 };
	for (int k = 0; k < 2; k++) {
		int32_t clicks = (knob_steps[k] - used[k]) / 4;
		if (!clicks)
			continue;
		used[k] += clicks * 4;
		if (!powered)
			continue;
		int fast = uptime_ms - last_click[k] < 40;
		last_click[k] = uptime_ms;
		if (!menu_open) {
			int i = k ? VOLTAGE : CURRENT;
			setting_change(i, clicks * setting_info[i].step * factor[digit + fast]);
		} else if (k) {
			setting_change(menu_row, clicks * setting_info[menu_row].step);
			if (menu_row == SOUND)
				sound_play(SOUND_START); /* to hear the volume */
		} else {
			menu_row += clicks;
			if (menu_row < FIRST_IN_MENU) menu_row = FIRST_IN_MENU;
			if (menu_row >= SETTINGS) menu_row = SETTINGS - 1;
		}
	}
}

/* Left button: holding it opens the menu. A short press selects the digit that the knobs change,
 * or closes the menu.
 * Right button: output on or off. In the menu it only switches off, so that turning the knob
 * cannot switch the output on by accident. */
static void buttons_apply(uint8_t now)
{
	static uint32_t since;
	static uint8_t done = 1; /* this press has had its effect */
	if (now & ~buttons & 1) {
		since = uptime_ms;
		done = 0;
	}
	if (now & buttons & 1 && !done && uptime_ms - since >= 600) {
		menu_open = !menu_open;
		done = 1;
	}
	if (~now & buttons & 1 && !done) {
		if (menu_open)
			menu_open = 0;
		else
			digit = (digit + 1) % 3;
	}
	if (now & ~buttons & 2) {
		if (out_is_on())
			out_off();
		else if (!menu_open)
			out_start(0);
	}
	buttons = now;
}

void inputs_poll(int tick)
{
	static const int8_t step[16] = { 0, 1, -1, 0, -1, 0, 0, 1, 1, 0, 0, -1, 0, -1, 1, 0 };
	static uint8_t prev = 0xFF, seen, count, stable = 3; /* a button held at power-on does nothing */
	uint8_t now = (IDR(GPIOB) >> 4) & 15;
	if (prev != 0xFF)
		for (int k = 0; k < 2; k++)
			knob_steps[k] -= step[((prev >> (2 * k)) & 3) << 2 | ((now >> (2 * k)) & 3)];
	prev = now;
	knobs_apply();
	if (tick) {
		power_poll();
		/* a button state counts after 20 ms without change */
		uint8_t b = (~IDR(GPIOC) >> 13) & 3;
		if (b != seen) {
			seen = b;
			count = 0;
		} else if (count < 20 && ++count == 20) {
			stable = b;
		}
		if (powered)
			buttons_apply(stable);
		else
			buttons = 3; /* a button held while switching on does nothing */
	}
}
