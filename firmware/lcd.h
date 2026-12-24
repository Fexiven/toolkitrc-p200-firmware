/* 240x240 colour screen. */
#pragma once
#include <stdint.h>

#define RGB(r, g, b) ((r) >> 3 << 11 | (g) >> 2 << 5 | (b) >> 3)

struct font {
	uint8_t height;
	const char *chars;
	const uint8_t *width;   /* per character */
	const uint16_t *offset; /* of the character in data */
	const uint8_t *data;    /* 2 bits per pixel */
};

void lcd_init(void);
void lcd_fill(int x, int y, int w, int h, uint16_t c);
int lcd_width(const struct font *f, const char *t);
enum align { LEFT, CENTER, RIGHT };
/* Text in a box of width w, which it fills completely. */
void lcd_text(int x, int y, int w, const struct font *f, const char *t, enum align align, uint16_t fg, uint16_t bg);
/* Area graph: one column per entry, height[] is below h. */
void lcd_graph(int x, int y, int w, int h, const uint8_t *height, uint16_t line, uint16_t area, uint16_t bg);
void backlight_init(void);
void backlight(int level); /* 0-10 */
