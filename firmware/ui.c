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
	DARK_BLUE = RGB(30, 48, 70), DARK_ORANGE = RGB(66, 47, 32),
};
/* icons in the tiny font */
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
enum { SLOTS = 25 };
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
	lcd_fill(6, 3, 86, 21, BAR);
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
	if (out_state && !out_is_on())
		pill("Stopping", BACK, ORANGE);
	else if (out_limit && out_state)
		pill(out_limit == LIMIT_POWER ? "Limit W" : "Limit A", BACK, ORANGE);
	else if (out_state)
		pill("On", BACK, GREEN);
	else
		pill("Off", out_message ? BACK : WHITE, out_message ? RED : LINE);

	text(number(b, m.temp, 1, 0), DEGREE "C");
	bar_label(1, 94, PILL_TEXT, 52, b, CENTER, GREY);
	text(number(b, m.vin, 3, 1), "V");
	bar_label(2, 186, PILL_TEXT, 48, out_on_ac() ? "AC" : b, RIGHT, GREY);
}

/* ---- graph: the last two minutes, voltage above current, each with its full scale ---- */
enum { SAMPLES = 192, EVERY = 625, STRIP = 20 };
static uint16_t history[2][SAMPLES]; /* mV, mA; the newest is at the end */
static uint8_t graph_old;

static void sample(void)
{
	static uint32_t last;
	if (uptime_ms - last < EVERY)
		return;
	last = uptime_ms;
	const int32_t now[2] = { m.vout, m.iout };
	for (int k = 0; k < 2; k++) {
		for (int i = 1; i < SAMPLES; i++)
			history[k][i - 1] = history[k][i];
		history[k][SAMPLES - 1] = now[k] > 0 ? now[k] : 0;
	}
	graph_old = 1;
}
/* least: full scale is at least this much, so that noise around zero stays flat */
static void draw_strip(int slot, int y, const uint16_t *v, int least, int decimals, uint16_t line, uint16_t area)
{
	char b[12];
	uint8_t height[SAMPLES];
	int top = least;
	for (int i = 0; i < SAMPLES; i++)
		if (v[i] > top)
			top = v[i];
	for (int i = 0; i < SAMPLES; i++)
		height[i] = v[i] * (STRIP - 1) / top;
	lcd_graph(0, y, SAMPLES, STRIP, height, line, area, BACK);
	number(b, top, 3, decimals);
	label(slot, SAMPLES + 1, y, 46, &tiny, b, RIGHT, line);
}

/* ---- main screen: current on the left and voltage on the right, like the knobs ---- */
static void draw_column(int slot, int x, int32_t now, int target, const char *unit, uint16_t colour, int limited)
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
	label(slot + 3, x + 46, 101, 68, &small, b, RIGHT, limited ? colour : WHITE);
	/* line under the digit that one knob click changes */
	static const char *const below[] = { "0", "00", ".000" }; /* as wide as the text from that digit on */
	if (changed(slot + 4, below[digit], WHITE, BACK)) {
		lcd_fill(x + 46, 125, 68, 2, BACK);
		lcd_fill(x + 114 - lcd_width(&small, below[digit]), 125, 14, 2, WHITE);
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
	draw_column(4, 3, amps, CURRENT, "Amps", ORANGE, out_state && out_limit == LIMIT_CURRENT);
	draw_column(9, 122, m.vout, VOLTAGE, "Volts", BLUE, 0);

	/* one line: why the output is off, how to get to the menu until it is first used, or the numbers */
	int unused = !out_state && !out_ms;
	if (changed(14, out_message ? out_message : unused ? "unused" : "", 0, 0)) {
		lcd_fill(0, 140, 240, 31, BACK);
		for (int slot = 15; slot < 18; slot++)
			shown[slot].text[0] = 0;
	}
	if (out_message) { /* "OVERCURRENT" as "Overcurrent" */
		char *p = text(b, out_message);
		while (--p > b)
			if (*p >= 'A' && *p <= 'Z')
				*p += 'a' - 'A';
		label(15, 0, 143, 240, &small, b, CENTER, RED);
	} else if (unused) {
		label(15, 0, 143, 240, &small, "Hold A for menu", CENTER, GREY);
	} else {
		int32_t mwh = out_mwh();
		if (out_state)
			text(number(b, mw, 3, 1), " W");
		else
			text(number(b, mwh, 3, mwh < 100000 ? 2 : 0), " Wh");
		label(16, 2, 143, 116, &small, b, CENTER, !out_state ? GREY : out_limit == LIMIT_POWER ? ORANGE : WHITE);
		uint32_t s = out_ms / 1000 % 360000;
		char *p = text(number(b, s / 3600, 0, 0), ":");
		*p++ = '0' + s / 600 % 6;
		p = text(number(p, s / 60 % 10, 0, 0), ":");
		*p++ = '0' + s / 10 % 6;
		number(p, s % 10, 0, 0);
		label(17, 122, 143, 116, &small, b, CENTER, GREY);
	}
	if (graph_old) {
		graph_old = 0;
		draw_strip(18, 171, history[0], 1000, 1, BLUE, DARK_BLUE);
		draw_strip(19, 193, history[1], 100, 2, ORANGE, DARK_ORANGE);
	}
}

/* ---- menu ---- */
enum { ROW = 20 };
static void menu_row_text(int row, const char *name, const char *value, uint16_t fg, uint16_t bg)
{
	int info = row >= SETTINGS - FIRST_IN_MENU, y = 29 + ROW * row + 4 * info, w = info ? 90 : 150;
	if (changed(4 + 2 * row, name, fg, bg)) {
		lcd_fill(0, y, 240, ROW, bg);
		lcd_text(10, y + 2, w, &tiny, name, LEFT, fg, bg);
	}
	if (changed(5 + 2 * row, value, fg, bg))
		lcd_text(10 + w, y + 2, 220 - w, &tiny, value, RIGHT, fg, bg);
}
static void draw_menu(void)
{
	char b[20];
	int row = 0;
	if (changed(3, "menu", 0, 0))
		lcd_fill(0, 30 + ROW * (SETTINGS - FIRST_IN_MENU), 240, 1, LINE);
	for (int i = FIRST_IN_MENU; i < SETTINGS; i++) {
		const struct setting *s = &setting_info[i];
		if (!setting[i])
			text(b, "Off");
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

/* ---- bottom bar: what turning and pressing the knobs does, and the USB-C port between them ---- */
static void draw_bottom(void)
{
	char b[12] = "";
	int32_t mw = usbc_mv * usbc_ma / 1000;
	int charging = mw > 500;
	if (charging || usb_ready)
		text(b, USB);
	if (charging && !menu_open)
		text(number(b + 1, mw, 3, 0), "W");
	bar_label(22, 6, 219, 88, menu_open ? TURN("A") " " PRESS "Back" : TURN("A") " " PRESS "Step", LEFT, ORANGE);
	bar_label(23, 94, 219, 51, b, CENTER, charging ? GREEN : BLUE);
	bar_label(24, 145, 219, 89, menu_open ? "Change " TURN("V") : out_is_on() ? "Stop" PRESS " " TURN("V") : "Start" PRESS " " TURN("V"), RIGHT, BLUE);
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
	graph_old = 1;
}

void ui_update(void)
{
	if (menu_drawn != menu_open)
		ui_init();
	sample();
	draw_top();
	if (menu_open)
		draw_menu();
	else
		draw_main();
	draw_bottom();
}
