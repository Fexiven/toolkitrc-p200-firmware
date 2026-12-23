/* 240x240 colour screen, 5x7 font (each character cell is 6x8 times scale). */
#pragma once
#include <stdint.h>

enum { BLACK = 0x0000, WHITE = 0xFFFF, GREY = 0x9CD3, GREEN = 0x07E0, YELLOW = 0xFFE0, CYAN = 0x07FF };

void lcd_init(void);
void lcd_fill(int x, int y, int w, int h, uint16_t c);
void lcd_char(int x, int y, char c, int scale, uint16_t fg);
void lcd_text(int x, int y, const char *t, int scale, uint16_t fg);
void backlight_init(void);
void backlight(int level); /* 0-10 */
