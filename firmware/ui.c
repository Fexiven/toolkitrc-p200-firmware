/* What the screen shows. Everything is drawn over in place, and only when it has changed. */
#include "hw.h"
#include "font.h"
#include "measure.h"
#include "output.h"
#include "panel.h"
#include "settings.h"
#include "ui.h"
#include "usb.h"
#include "usbc.h"

enum {
	BACK = RGB(11, 14, 18), BAR = RGB(21, 26, 33), LINE = RGB(42, 49, 59),
	WHITE = RGB(238, 241, 245), GREY = RGB(154, 165, 179),
	BLUE = RGB(109, 179, 255), ORANGE = RGB(255, 164, 92), GREEN = RGB(61, 220, 132), RED = RGB(255, 107, 97),
};
/* icons in the tiny font */
#define BOLT "\1"
#define USB "\2"
#define TURN(name) "\4" name "\5"
#define PRESS "\6"
#define DEGREE "\7"

/* ---- text building: each function appends at b and returns the new end ---- */
static char *text(char *b, const char *t)
{
	while (*t)
		*b++ = *t++;
	*b = 0;
	return b;
}
/* v has `have` decimals, show `show` of them, rounded. */
static char *number(char *b, int32_t v, int have, int show)
{
	char digits[12];
	int n = 0;
	if (v < 0) {
		*b++ = '-';
		v = -v;
	}
	for (; have > show; have--)
		v = (v + (have - 1 == show ? 5 : 0)) / 10;
	do {
		digits[n++] = '0' + v % 10;
		v /= 10;
	} while (v || n <= show);
	while (n) {
		*b++ = digits[--n];
		if (n == show && show)
			*b++ = '.';
	}
	*b = 0;
	return b;
}

/* ---- labels: a slot remembers what is on the screen ---- */
enum { SLOTS = 24 };
static struct {
	char text[20];
	uint16_t fg, bg;
} shown[SLOTS];

static int changed(int slot, const char *t, uint16_t fg, uint16_t bg)
{
	int same = shown[slot].fg == fg && shown[slot].bg == bg, i = 0;
	do
		same &= shown[slot].text[i] == t[i];
	while (t[i++]);
	if (same)
		return 0;
	text(shown[slot].text, t);
	shown[slot].fg = fg;
	shown[slot].bg = bg;
	return 1;
}
static void label(int slot, int x, int y, int w, const struct font *f, const char *t, enum align align, uint16_t fg)
{
	if (changed(slot, t, fg, BACK))
		lcd_text(x, y, w, f, t, align, fg, BACK);
}

/* ---- top bar ---- */
enum { PILL_TEXT = 6 };
static void pill(const char *t, uint16_t fg, uint16_t bg)
{
	static const uint8_t inset[21] = { 6, 4, 3, 2, 1, 1, [15] = 1, 1, 2, 3, 4, 6 };
	if (!changed(0, t, fg, bg))
		return;
	int w = lcd_width(&tiny, t) + 14;
	lcd_fill(6, 3, 118, 21, BAR);
	for (int row = 0; row < 21; row++)
		lcd_fill(6 + inset[row], 3 + row, w - 2 * inset[row], 1, bg);
	lcd_text(13, PILL_TEXT, w - 14, &tiny, t, LEFT, fg, bg);
}
static void bar_label(int slot, int x, int y, int w, const char *t, enum align align, uint16_t fg)
{
	if (changed(slot, t, fg, BAR))
		lcd_text(x, y, w, &tiny, t, align, fg, BAR);
}
static void draw_top(void)
{
	char b[12];
	if (out_limit && out_state)
		pill(out_limit == LIMIT_POWER ? "Power limit" : "Current limit", BACK, ORANGE);
	else if (out_state)
		pill("On", BACK, GREEN);
	else
		pill("Off", out_message ? BACK : WHITE, out_message ? RED : LINE);

	text(number(b, m.vin, 3, 1), "V");
	bar_label(1, 188, PILL_TEXT, 46, out_on_ac() ? "AC" : b, RIGHT, GREY);
	int32_t mw = usbc_mv * usbc_ma / 1000;
	if (mw > 500) {
		text(number(text(b, BOLT), mw, 3, 0), "W");
		bar_label(2, 125, PILL_TEXT, 61, b, CENTER, GREEN);
	} else {
		bar_label(2, 125, PILL_TEXT, 61, usb_ready ? USB "PC" : "", CENTER, BLUE);
	}
}

/* ---- main screen: current on the left and voltage on the right, like the knobs ---- */
static void draw_column(int slot, int x, int32_t now, int target, const char *unit, uint16_t colour)
{
	static int filled[2];
	char b[12];
	number(b, now, 3, 2);
	label(slot, x, 53, 114, &medium, b, RIGHT, out_state ? colour : GREY);
	label(slot + 1, x + 3, 31, 100, &tiny, unit, LEFT, GREY);

	int width = !out_state || now <= 0 ? 0 : now >= setting[target] ? 104 : now * 104 / setting[target];
	int *old = &filled[target];
	if (changed(slot + 2, "bar", colour, 0) || *old != width) {
		lcd_fill(x + 5, 89, width, 4, colour);
		lcd_fill(x + 5 + width, 89, 104 - width, 4, LINE);
		*old = width;
	}

	number(b, setting[target], 3, 2);
	label(slot + 3, x + 46, 101, 68, &small, b, RIGHT, WHITE);
	/* line under the digit that one knob click changes */
	if (changed(slot + 4, coarse ? "10" : "1", WHITE, BACK)) {
		lcd_fill(x + 46, 125, 68, 2, BACK);
		lcd_fill(x + 114 - (coarse ? 30 : 15), 125, 14, 2, WHITE);
	}
}
static void draw_main(void)
{
	static uint32_t last;
	char b[20];
	if (changed(3, "main", 0, 0)) {
		lcd_fill(119, 34, 1, 100, LINE);
		lcd_fill(0, 139, 240, 1, LINE);
		lcd_text(6, 105, 41, &tiny, "Limit", LEFT, GREY, BACK);
		lcd_text(125, 105, 41, &tiny, "Set", LEFT, GREY, BACK);
	}
	if (uptime_ms - last < 100)
		return;
	last = uptime_ms;
	int32_t amps = m.iout < 0 && m.iout > -20 ? 0 : m.iout, mw = m.vout * amps / 1000;
	draw_column(4, 3, amps, CURRENT, "Amps", ORANGE);
	draw_column(9, 122, m.vout, VOLTAGE, "Volts", BLUE);

	if (changed(14, out_message ? out_message : "", 0, 0)) {
		lcd_fill(0, 140, 240, 74, BACK);
		for (int slot = 15; slot < 20; slot++)
			shown[slot].text[0] = 0;
	}
	text(number(b, m.temp, 1, 0), DEGREE "C");
	label(18, 162, 146, 74, &tiny, b, RIGHT, GREY);
	if (out_message) { /* "OVERCURRENT" as "Overcurrent" */
		char *p = text(b, out_message);
		while (--p > b)
			if (*p >= 'A' && *p <= 'Z')
				*p += 'a' - 'A';
		label(15, 8, 178, 228, &small, b, LEFT, RED);
		return;
	}
	number(b, mw, 3, 1);
	label(16, 4, 158, 141, &large, b, RIGHT, out_state ? WHITE : GREY);
	label(17, 147, 181, 16, &tiny, "W", LEFT, GREY);
	uint32_t s = out_ms / 1000 % 360000;
	char *p = text(number(b, s / 3600, 0, 0), ":");
	*p++ = '0' + s / 600 % 6;
	p = text(number(p, s / 60 % 10, 0, 0), ":");
	*p++ = '0' + s / 10 % 6;
	number(p, s % 10, 0, 0);
	label(19, 164, 193, 72, &tiny, b, RIGHT, GREY);
}

/* ---- menu ---- */
static void menu_row_text(int row, const char *name, const char *value, uint16_t fg, uint16_t bg)
{
	int y = 29 + 22 * row + (row > SETTINGS - FIRST_IN_MENU - 1 ? 6 : 0);
	if (!changed(4 + 2 * row, name, fg, bg) & !changed(5 + 2 * row, value, fg, bg))
		return;
	lcd_fill(0, y, 240, 22, bg);
	lcd_text(10, y + 3, 100, &tiny, name, LEFT, fg, bg);
	lcd_text(110, y + 3, 120, &tiny, value, RIGHT, fg, bg);
}
static void draw_menu(void)
{
	char b[20];
	int row = 0;
	if (changed(3, "menu", 0, 0))
		lcd_fill(0, 141, 240, 1, LINE);
	for (int i = FIRST_IN_MENU; i < SETTINGS; i++) {
		const struct setting *s = &setting_info[i];
		if (s->max == 1)
			text(b, setting[i] ? "On" : "Off");
		else
			text(number(b, setting[i], s->decimals, s->decimals), s->unit);
		menu_row_text(row++, s->label, b, menu_row == i ? BACK : WHITE, menu_row == i ? BLUE : BACK);
	}
	text(number(b, out_mwh(), 3, 2), " Wh");
	menu_row_text(row++, "Energy", b, GREY, BACK);
	int charging = usbc_ma > 50;
	const char *port = usb_ready ? "PC connected" : !charging ? "Free" : *usbc_protocol() ? usbc_protocol() : "Charging";
	menu_row_text(row++, "USB-C", port, GREY, BACK);
	text(number(text(number(b, usbc_mv, 3, 1), " V "), usbc_ma, 3, 2), " A");
	menu_row_text(row, "", charging ? b : "", GREY, BACK);
	backlight(setting[BRIGHTNESS]);
}

/* ---- bottom bar: what turning and pressing the knobs does ---- */
static void draw_bottom(void)
{
	bar_label(20, 6, 219, 90, menu_open ? TURN("A") " " PRESS "Back" : TURN("A") " " PRESS "Step", LEFT, ORANGE);
	bar_label(21, 110, 219, 124, menu_open ? "Change " TURN("V") : "Output" PRESS " " TURN("V"), RIGHT, BLUE);
}

static uint8_t menu_drawn;

void ui_init(void)
{
	for (unsigned i = 0; i < sizeof shown; i++)
		((volatile uint8_t *)shown)[i] = 0;
	lcd_fill(0, 0, 240, 28, BAR);
	lcd_fill(0, 28, 240, 186, BACK);
	lcd_fill(0, 214, 240, 26, BAR);
	menu_drawn = menu_open;
}

void ui_update(void)
{
	if (menu_drawn != menu_open)
		ui_init();
	draw_top();
	if (menu_open)
		draw_menu();
	else
		draw_main();
	draw_bottom();
}
