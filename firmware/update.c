#include "hw.h"
#include "flash.h"
#include "measure.h"
#include "update.h"
#include "usb.h"

/* ---- self-update ----
 * ustart SIZE            erase the staging area
 * w OFFSET DATA          write up to 32 bytes there
 * uinstall SIZE CRC      check the whole image, copy it over the app, start it
 * All numbers are hex. A power cut during the copy leaves a broken app; the
 * bootloader runs first and can flash a new one over USB. */

/* Runs from RAM: it overwrites the code that called it, then starts the new app.
 * It jumps there directly: after a chip reset the bootloader would enter USB disk mode. */
__attribute__((section(".ramcode"), noinline, noreturn, long_call))
static void install(uint32_t size)
{
	for (int attempt = 0; attempt < 5; attempt++) {
		int bad = 0;
		for (uint32_t o = 0; o < size; o += 2) {
			if (o % PAGE == 0)
				flash_erase(APP + o);
			flash_put(APP + o, R16(STAGE + o));
		}
		for (uint32_t o = 0; o < size; o += 2)
			bad |= R16(APP + o) != R16(STAGE + o);
		if (!bad)
			break;
	}
	FLASH_CR = 0x80;
	__asm__ volatile("dsb\n isb\n msr msp, %0\n bx %1\n" :: "r"(R32(APP)), "r"(R32(APP + 4)));
	__builtin_unreachable();
}

static uint32_t crc32(uint32_t a, uint32_t n)
{
	uint32_t crc = ~0u;
	for (uint32_t i = 0; i < n; i++) {
		crc ^= *(volatile uint8_t *)(a + i);
		for (int k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
		if (i % 1024 == 0)
			service();
	}
	return ~crc;
}
static int nibble(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}
/* Parse " hex" at *p. Returns 0 if there is no number of 1-8 digits. */
static int arg(const char **p, uint32_t *v)
{
	int n = 0;
	*v = 0;
	if (**p == ' ')
		(*p)++;
	for (; nibble(**p) >= 0; (*p)++, n++)
		*v = *v << 4 | nibble(**p);
	return n > 0 && n <= 8;
}
void cmd_ustart(const char *p)
{
	uint32_t size;
	if (!arg(&p, &size) || *p || size < 0x100 || size > SLOT_BYTES || size & 3) {
		reply("error: size");
		return;
	}
	flash_unlock();
	for (uint32_t o = 0; o < size; o += PAGE) {
		flash_erase(STAGE + o);
		service();
	}
	reply("ok");
}
void cmd_write(const char *p)
{
	uint32_t off, v;
	if (!arg(&p, &off) || *p++ != ' ' || off & 1 || off >= SLOT_BYTES)
		goto bad;
	flash_unlock(); /* saving the settings locks it */
	for (; *p; p += 4, off += 2) {
		int n[4];
		for (int i = 0; i < 4; i++)
			if ((n[i] = nibble(p[i])) < 0) /* also stops at the end of the string */
				goto bad;
		v = n[2] << 12 | n[3] << 8 | n[0] << 4 | n[1];
		if (off >= SLOT_BYTES)
			goto bad;
		flash_put(STAGE + off, v);
		if (R16(STAGE + off) != v)
			goto bad;
	}
	reply("ok");
	return;
bad:
	reply("error: write");
}
void cmd_uinstall(const char *p)
{
	uint32_t size, crc, sp = R32(STAGE), pc = R32(STAGE + 4);
	if (!arg(&p, &size) || !arg(&p, &crc) || *p || size < 0x100 || size > SLOT_BYTES || size & 3) {
		reply("error: arguments");
		return;
	}
	if (crc32(STAGE, size) != crc) {
		reply("error: crc");
		return;
	}
	if ((sp & 0x2FFE0003) != 0x20000000 || !(pc & 1) || pc < APP || pc >= APP + size) {
		reply("error: not an app image");
		return;
	}
	reply("ok");
	usb_detach();
	adc_stop(); /* DMA must not write into the memory of the next program */
	flash_unlock();
	install(size);
}
