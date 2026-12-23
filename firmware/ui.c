/* What the screen shows. */
#include "hw.h"
#include "lcd.h"
#include "measure.h"
#include "output.h"
#include "panel.h"
#include "settings.h"
#include "ui.h"

/* Fixed-point number, right aligned in `width` characters. v has `have` decimals, show `show`. */
static void format(char *b, int width, int32_t v, int have, int show)
{
	int neg = v < 0, n = 0;
	uint32_t u = neg ? -(uint32_t)v : (uint32_t)v;
	for (; have > show; have--)
		u = (u + (have - 1 == show ? 5 : 0)) / 10;
	b[width] = 0;
	int p = width;
	int nonzero = u != 0;
	do {
		if (n == show && show)
			b[--p] = '.';
		b[--p] = '0' + u % 10;
		u /= 10;
		n++;
	} while (p > 0 && (u || n <= show));
	if (neg && nonzero && p)
		b[--p] = '-';
	while (p)
		b[--p] = ' ';
}

enum { SLOTS = 20 };
static char shown[SLOTS][20];

/* Redraw only the characters that changed. */
static void ui_value(int slot, int x, int y, const char *t, int scale, uint16_t fg)
{
	static uint16_t colour[SLOTS];
	if (colour[slot] != fg) {
		colour[slot] = fg;
		for (int i = 0; i < 20; i++)
			((volatile char *)shown[slot])[i] = 0;
	}
	for (int i = 0; t[i] && i < 20; i++)
		if (shown[slot][i] != t[i]) {
			shown[slot][i] = t[i];
			lcd_char(x + i * 6 * scale, y, t[i], scale, fg);
			service();
		}
}

static void main_frame(void)
{
	lcd_text(200, 48, "V", 3, GREY);
	lcd_text(200, 92, "A", 3, GREY);
	lcd_text(200, 132, "W", 3, GREY);
	lcd_fill(0, 160, 240, 1, GREY);
	lcd_text(6, 170, "SET", 2, GREY);
	lcd_text(150, 170, "V", 2, GREY);
	lcd_text(150, 196, "A", 2, GREY);
	lcd_text(180, 170, "STEP", 2, GREY);
	lcd_fill(0, 216, 240, 1, GREY);
	lcd_text(6, 222, "IN", 2, GREY);
	lcd_text(102, 222, "V", 2, GREY);
	lcd_text(222, 222, "C", 2, GREY);
}

static void draw_title(void)
{
	char b[20];
	const char *t = out_max_power() > 100000 ? "OUTPUT OFF     210W" : "OUTPUT OFF     100W";
	uint16_t fg = CYAN;
	if (out_state) {
		t = !out_limit ? "OUTPUT ON        CV" : out_limit == LIMIT_POWER ? "OUTPUT ON        CP" : "OUTPUT ON        CC";
		fg = GREEN;
	} else if (out_message) {
		t = out_message;
		fg = YELLOW;
	}
	for (int i = 0; i < 19; i++)
		b[i] = *t ? *t++ : ' ';
	b[19] = 0;
	ui_value(0, 6, 6, b, 2, fg);
}

static void draw_settings(void)
{
	char b[8];
	format(b, 5, setting[VOLTAGE], 3, 2);
	ui_value(1, 54, 166, b, 3, GREEN);
	format(b, 5, setting[CURRENT], 3, 2);
	ui_value(2, 54, 191, b, 3, GREEN);
	ui_value(3, 180, 196, coarse ? "X10" : "X1 ", 2, YELLOW);
}

/* Mean of 8 measurements, one every 50 ms. */
static void draw_readings(void)
{
	static uint32_t last;
	static int32_t vout, iout;
	static int n;
	char b[8];

	if (uptime_ms - last < 50)
		return;
	last = uptime_ms;
	measure();
	vout += m.vout;
	iout += m.iout;
	if (++n < 8)
		return;
	format(b, 5, vout / n, 3, 2);
	ui_value(4, 40, 34, b, 5, WHITE);
	format(b, 5, iout / n, 3, 2);
	ui_value(5, 40, 78, b, 5, WHITE);
	int32_t mw = (vout / n) * (iout / n) / 1000;
	format(b, 5, mw, 3, mw < 99995 ? 2 : 1);
	ui_value(8, 70, 124, b, 4, WHITE);
	format(b, 5, m.vin, 3, 1);
	ui_value(6, 36, 222, b, 2, GREY);
	format(b, 5, m.temp, 1, 1);
	ui_value(7, 156, 222, b, 2, GREY);
	vout = iout = n = 0;
}

/* One line of the menu: text on the left, value on the right. */
static void menu_line(int line, const char *label, const char *value, const char *unit, uint16_t fg)
{
	char b[20];
	int n = 0;
	for (int i = 0; i < 19; i++)
		b[i] = ' ';
	b[19] = 0;
	for (; *label; label++)
		b[n++] = *label;
	for (n = 11; *value; value++)
		b[n++] = *value;
	for (n = 16; *unit; unit++)
		b[n++] = *unit;
	ui_value(line + 1, 6, 34 + 25 * line, b, 2, fg);
}

static void draw_menu(void)
{
	char b[8];
	int line = 0;
	for (int i = FIRST_IN_MENU; i < SETTINGS; i++) {
		const struct setting *s = &setting_info[i];
		if (i == SOFT_OFF) {
			menu_line(line++, s->label, setting[i] ? "   ON" : "  OFF", "", menu_row == i ? YELLOW : WHITE);
			continue;
		}
		format(b, 5, setting[i], s->decimals, s->decimals);
		menu_line(line++, s->label, b, s->unit, menu_row == i ? YELLOW : WHITE);
	}
	uint32_t s = out_ms / 1000;
	char t[6] = { '0' + s / 36000 % 10, '0' + s / 3600 % 10, ':', '0' + s / 600 % 6, '0' + s / 60 % 10, 0 };
	menu_line(line++, "TIME ON", t, "H", GREY);
	format(b, 5, out_mah(), 3, out_mah() < 99995 ? 2 : 1);
	menu_line(line++, "CHARGE", b, "AH", GREY);
	format(b, 5, out_mwh(), 3, out_mwh() < 99995 ? 2 : 1);
	menu_line(line, "ENERGY", b, "WH", GREY);
	backlight(setting[BRIGHTNESS]);
}

static uint8_t menu_drawn;

void ui_init(void)
{
	for (unsigned i = 0; i < sizeof shown; i++)
		((volatile char *)shown)[i] = 0;
	lcd_fill(0, 26, 240, 214, BLACK);
	lcd_fill(0, 26, 240, 1, GREY);
	menu_drawn = menu_open;
	if (!menu_open)
		main_frame();
}

void ui_update(void)
{
	if (menu_drawn != menu_open)
		ui_init();
	draw_title();
	if (menu_open) {
		draw_menu();
	} else {
		draw_settings();
		draw_readings();
	}
}
