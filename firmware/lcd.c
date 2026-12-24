#include "hw.h"
#include "lcd.h"

/* ---- screen: ST7789, 240x240, SPI1 mode 3. CS PA4, D/C PA6, reset PB2 ---- */

static void spi_byte(uint8_t b)
{
	for (uint32_t t = 0; t < 10000 && !(SPI_SR & 2); t++)
		;
	SPI_DR = b;
}
static void spi_idle(void)
{
	for (uint32_t t = 0; t < 10000 && !(SPI_SR & 2); t++)
		;
	for (uint32_t t = 0; t < 10000 && (SPI_SR & 0x80); t++)
		;
}
static void lcd_cmd(uint8_t c, const uint8_t *data, int n)
{
	BRR(GPIOA) = 1u << 6;
	BRR(GPIOA) = 1u << 4;
	spi_byte(c);
	spi_idle();
	BSRR(GPIOA) = 1u << 6;
	while (n--)
		spi_byte(*data++);
	spi_idle();
	BSRR(GPIOA) = 1u << 4;
}
/* Open a window for pixels; the caller sends them and then calls lcd_end(). */
static void lcd_begin(int x, int y, int w, int h)
{
	uint8_t c[4] = { 0, x, 0, x + w - 1 }, r[4] = { 0, y, 0, y + h - 1 };
	lcd_cmd(0x2A, c, 4);
	lcd_cmd(0x2B, r, 4);
	lcd_cmd(0x2C, 0, 0);
	BRR(GPIOA) = 1u << 4;
}
static void lcd_end(void)
{
	spi_idle();
	BSRR(GPIOA) = 1u << 4;
}
static void pixel(uint16_t c)
{
	spi_byte(c >> 8);
	spi_byte(c);
}
void lcd_fill(int x, int y, int w, int h, uint16_t c)
{
	if (!w)
		return;
	lcd_begin(x, y, w, h);
	for (int j = 0; j < h; j++) {
		for (int i = 0; i < w; i++)
			pixel(c);
		service();
	}
	lcd_end();
}

static int find(const struct font *f, char c)
{
	int g = 0;
	while (f->chars[g] && f->chars[g] != c)
		g++;
	return f->chars[g] ? g : 0;
}

int lcd_width(const struct font *f, const char *t)
{
	int w = 0;
	while (*t)
		w += f->width[find(f, *t++)];
	return w;
}

/* a third steps from bg to fg */
static uint16_t blend(uint16_t fg, uint16_t bg, int a)
{
	int r = (fg >> 11) * a + (bg >> 11) * (3 - a);
	int g = (fg >> 5 & 63) * a + (bg >> 5 & 63) * (3 - a);
	int b = (fg & 31) * a + (bg & 31) * (3 - a);
	return r / 3 << 11 | g / 3 << 5 | b / 3;
}

void lcd_text(int x, int y, int w, const struct font *f, const char *t, enum align align, uint16_t fg, uint16_t bg)
{
	uint16_t colour[4];
	for (int a = 0; a < 4; a++)
		colour[a] = blend(fg, bg, a);
	int pad = (w - lcd_width(f, t)) * (int)align / 2;

	lcd_begin(x, y, w, f->height);
	for (int row = 0; row < f->height; row++) {
		int left = w;
		for (int i = 0; i < pad; i++, left--)
			pixel(bg);
		for (const char *c = t; *c && left; c++) {
			int g = find(f, *c), bit = row * f->width[g];
			for (int i = 0; i < f->width[g] && left; i++, bit++, left--)
				pixel(colour[f->data[f->offset[g] + bit / 4] >> (6 - bit % 4 * 2) & 3]);
		}
		for (; left; left--)
			pixel(bg);
		service();
	}
	lcd_end();
}

void lcd_graph(int x, int y, int w, int h, const uint8_t *height, uint16_t line, uint16_t area, uint16_t bg)
{
	lcd_begin(x, y, w, h);
	for (int level = h - 1; level >= 0; level--) {
		int before = height[0];
		for (int i = 0; i < w; i++) {
			int now = height[i], low = now < before ? now : before, high = now < before ? before : now;
			pixel(level > high ? bg : level >= low - 1 ? line : area);
			before = now;
		}
		service();
	}
	lcd_end();
}

void lcd_init(void)
{
	static const uint8_t porch[] = { 0x0C, 0x0C, 0x00, 0x33, 0x33 };
	static const uint8_t init[][2] = { /* command, value: panel voltages, format, rotation */
		{ 0xB7, 0x35 }, { 0xBB, 0x30 }, { 0xC2, 0x01 }, { 0xC3, 0x18 }, { 0xC4, 0x20 },
		{ 0xC6, 0x0F }, { 0x3A, 0x55 }, { 0x36, 0x60 },
	};
	RCC_APB2ENR |= 1u << 12;
	BSRR(GPIOA) = 1u << 4;
	pin_mode(GPIOA, 4, 0x3);
	pin_mode(GPIOA, 5, 0xB);
	pin_mode(GPIOA, 6, 0x3);
	pin_mode(GPIOA, 7, 0xB);
	SPI_CR1 = 0;
	SPI_CR2 = 0;
	SPI_CR1 = 0x0307; /* master, mode 3, /2, software NSS */
	SPI_CR1 = 0x0347;
	BRR(GPIOB) = 1u << 2;
	pin_mode(GPIOB, 2, 0x2);
	wait_ms(20);
	BSRR(GPIOB) = 1u << 2;
	wait_ms(120);
	lcd_cmd(0x11, 0, 0);
	wait_ms(120);
	lcd_cmd(0xB2, porch, sizeof porch);
	for (unsigned i = 0; i < sizeof init / sizeof init[0]; i++)
		lcd_cmd(init[i][0], &init[i][1], 1);
	lcd_cmd(0x21, 0, 0);
	lcd_fill(0, 0, 240, 240, 0);
	lcd_cmd(0x29, 0, 0);
}

/* PB3, 1 kHz PWM from TIM2 channel 2. level: 0-10 */
void backlight(int level) { TIM2_CCR2 = level * 100; }

void backlight_init(void)
{
	RCC_APB1ENR |= 1;
	TIM2_CR1 = 0;
	TIM2_PSC = 71;
	TIM2_ARR = 999;
	TIM2_CCR2 = 0;
	TIM2_CCMR1 = 0x6800;
	TIM2_CCER = 0x10;
	TIM2_CR1 = 0x81;
	pin_mode(GPIOB, 3, 0xB);
}
