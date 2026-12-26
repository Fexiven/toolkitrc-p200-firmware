#include "hw.h"
#include "measure.h"
#include "panel.h"
#include "settings.h"
#include "usbc.h"

enum { ADDRESS = 0x3C };
enum { SCL = 1 << 10, SDA = 1 << 11 }; /* GPIOB, open drain with pull-ups on the board */
enum { USB_POWER = 6000 }; /* mV; below this the P200 itself runs from the port */

int32_t usbc_mv, usbc_ma;
static int protocol; /* register 6: bit 7 = fast charging, bits 0-3 = protocol */

/* ---- I2C, about 100 kHz. One transfer takes 0.4 ms. ---- */
static void line(uint32_t pin, int high)
{
	if (high)
		BSRR(GPIOB) = pin;
	else
		BRR(GPIOB) = pin;
	for (volatile int i = 0; i < 30; i++)
		;
}
static void start(void)
{
	line(SDA, 1);
	line(SCL, 1);
	line(SDA, 0);
	line(SCL, 0);
}
static void stop(void)
{
	line(SDA, 0);
	line(SCL, 1);
	line(SDA, 1);
	service(); /* several transfers in a row take more than a millisecond */
}
/* Clocks out 8 bits and the acknowledge bit, returns the 9 bits seen on the bus. */
static uint32_t transfer(uint32_t byte, int ack)
{
	uint32_t out = byte << 1 | !ack, in = 0;
	for (int bit = 8; bit >= 0; bit--) {
		line(SDA, out >> bit & 1);
		line(SCL, 1);
		in = in << 1 | (IDR(GPIOB) & SDA ? 1 : 0);
		line(SCL, 0);
	}
	return in;
}
static void write_reg(int reg, int value)
{
	start();
	transfer(ADDRESS << 1, 0);
	transfer(reg, 0);
	transfer(value, 0);
	stop();
}
/* Returns 0 if the chip does not answer. */
static int read_reg(int reg)
{
	start();
	int missing = transfer(ADDRESS << 1, 0) & 1;
	transfer(reg, 0);
	start();
	transfer(ADDRESS << 1 | 1, 0);
	int value = transfer(0xFF, 0) >> 1;
	stop();
	return missing ? 0 : value;
}

void usbc_init(void)
{
	BSRR(GPIOB) = SCL | SDA;
	pin_mode(GPIOB, 10, 0x6);
	pin_mode(GPIOB, 11, 0x6);
}

/* Off when the P200 is off, because the port keeps the supply alive, and when a battery at the
 * input is empty. Registers 0x15 and 0x16: unlock, switch off. */
static void set_port(void)
{
	int empty = m.vin > USB_POWER && m.vin < setting[MIN_INPUT] * 100;
	if (powered && !empty) {
		write_reg(0x16, 0);
		write_reg(0x15, 0);
		return;
	}
	write_reg(0x15, 0x20);
	write_reg(0x15, 0x40);
	write_reg(0x15, 0x80);
	write_reg(0x16, 1);
}

const char *usbc_protocol(void)
{
	static const char *const name[] = {
		"", "QC 2.0", "QC 3.0", "FCP", "SCP", "PD", "PD PPS", "PE 1.1", "PE 2.0", "LVDC", "SFCP", "AFC"
	};
	unsigned n = protocol & 15;
	return protocol & 0x80 && n < sizeof name / sizeof name[0] ? name[n] : "";
}

/* One step every 50 ms. */
void usbc_poll(void)
{
	static uint32_t last;
	static int step;
	if (uptime_ms - last < 50)
		return;
	last = uptime_ms;
	switch (step++ % 5) {
	case 0: set_port(); break;
	case 1: write_reg(0x13, 2); break; /* measuring on */
	case 2: usbc_mv = (read_reg(0x31) << 4 | (read_reg(0x32) & 15)) * 6; break;
	case 3: protocol = read_reg(6); break;
	case 4: usbc_ma = (read_reg(0x33) << 4 | read_reg(0x35) >> 4) * 5 / 2; break;
	}
}
