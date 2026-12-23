/* Text commands from the PC. To add one: write a cmd_ function and add it to the table. */
#include "hw.h"
#include "commands.h"
#include "measure.h"
#include "output.h"
#include "panel.h"
#include "settings.h"
#include "update.h"
#include "usb.h"

static void cmd_read(const char *p)
{
	(void)p;
	measure();
	put_str("raw=");
	for (int i = 0; i < 6; i++) {
		if (i) put_char(',');
		put_dec(m.raw[i]);
	}
	put_field(" cal=", m.cal);
	if (m.cal) {
		put_field(" vin_mv=", m.vin);
		put_field(" vout_mv=", m.vout);
		put_field(" iin_ma=", m.iin);
		put_field(" iout_ma=", m.iout);
	}
	put_field(" knob1=", knob_steps[0]);
	put_field(" knob2=", knob_steps[1]);
	put_field(" btn=", buttons);
	put_field(" set_mv=", setting[VOLTAGE]);
	put_field(" set_ma=", setting[CURRENT]);
	put_field(" out=", out_state == 2);
	put_str(out_state != 2 ? " mode=off" : !out_limit ? " mode=cv" : out_limit == LIMIT_POWER ? " mode=cp" : " mode=cc");
	put_field(" drive_mv=", out_state == 2 ? out_drive : 0);
	put_field(" max_w=", out_max_power() / 1000);
	put_field(" s=", out_ms / 1000);
	put_field(" mah=", out_mah());
	put_field(" mwh=", out_mwh());
	if (out_message) {
		put_str(" why=");
		for (const char *c = out_message; *c; c++)
			put_char(*c == ' ' ? '_' : *c);
	}
	put_str("\n");
	text_flush();
}

static void cmd_info(const char *p)
{
	(void)p;
	put_str("p200-open " VERSION);
	put_field(" mhz=", clock_mhz);
	put_field(" hse=", hse_ok);
	put_field(" flash_kb=", R16(0x1FFFF7E0));
	put_str(" obr="); put_hex(FLASH_OBR, 8);
	put_str(" wrpr="); put_hex(FLASH_WRPR, 8);
	put_field(" on=", powered);
	put_field(" up_ms=", uptime_ms);
	put_str("\n");
	text_flush();
}

/* Whole flash as "address hex" lines, then a CRC-32 (zlib compatible). */
static void cmd_dump(const char *p)
{
	(void)p;
	uint32_t crc = ~0u;
	for (uint32_t a = 0; a < FLASH_BYTES; a += 32) {
		put_hex(FLASH_BASE + a, 8);
		put_char(' ');
		for (uint32_t i = 0; i < 32; i++) {
			uint8_t b = *(volatile uint8_t *)(FLASH_BASE + a + i);
			put_hex(b, 2);
			crc ^= b;
			for (int k = 0; k < 8; k++)
				crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
		}
		put_char('\n');
		if (!text_flush())
			return;
		service();
	}
	put_str("crc32 ");
	put_hex(~crc, 8);
	put_char('\n');
	text_flush();
}

/* Reads " 123" at *p. Returns -1 if there is no number. */
static int32_t number(const char **p)
{
	int32_t v = 0;
	int n = 0;
	if (**p != ' ')
		return -1;
	for (++*p; **p >= '0' && **p <= '9' && n < 6; ++*p, n++)
		v = v * 10 + **p - '0';
	return n ? v : -1;
}
static int allowed(int i, int32_t v) { return v >= setting_info[i].min && v <= setting_info[i].max; }

/* "set MILLIVOLTS MILLIAMPS" changes both at once. Out of range is refused, not clamped. */
static void cmd_set(const char *p)
{
	int32_t mv = number(&p), ma = number(&p);
	if (*p || !allowed(VOLTAGE, mv) || !allowed(CURRENT, ma)) {
		reply("error: set MILLIVOLTS MILLIAMPS, 1000-30000 and 10-10000");
		return;
	}
	setting[VOLTAGE] = mv;
	setting[CURRENT] = ma;
	reply("ok");
}

/* "config" lists all settings as name=value:min:max:decimals, "config NAME VALUE" changes one. */
static void cmd_config(const char *p)
{
	if (!*p) {
		for (int i = 0; i < SETTINGS; i++) {
			if (i) put_char(' ');
			put_str(setting_info[i].name);
			put_field("=", setting[i]);
			put_field(":", setting_info[i].min);
			put_field(":", setting_info[i].max);
			put_field(":", setting_info[i].decimals);
		}
		reply("");
		return;
	}
	p++;
	for (int i = 0; i < SETTINGS; i++) {
		const char *n = setting_info[i].name, *q = p;
		while (*n && *n == *q)
			n++, q++;
		if (*n || *q != ' ')
			continue;
		int32_t v = number(&q);
		if (*q || !allowed(i, v))
			break;
		setting[i] = v;
		reply("ok");
		return;
	}
	reply("error: config NAME VALUE, see config");
}

/* Restart into the bootloader. It gives the PC about 400 ms to connect. */
static void cmd_bootloader(const char *p)
{
	(void)p;
	reply("ok");
	usb_detach();
	SCB_AIRCR = 0x05FA0004;
	for (;;)
		;
}

static void cmd_on(const char *p)
{
	(void)p;
	out_start(1);
	reply(out_message ? out_message : "ok");
}
static void cmd_off(const char *p)
{
	(void)p;
	out_off();
	reply("ok");
}

static const struct {
	const char *name;
	void (*run)(const char *p); /* p is the text after the name */
	int keeps_output; /* 0: the output is switched off first. Needed if it blocks or writes flash. */
} commands[] = {
	{ "read", cmd_read, 1 },
	{ "info", cmd_info, 1 },
	{ "set", cmd_set, 1 },
	{ "config", cmd_config, 1 },
	{ "on", cmd_on, 1 },
	{ "off", cmd_off, 1 },
	{ "dump", cmd_dump, 0 },
	{ "bootloader", cmd_bootloader, 0 },
	{ "ustart", cmd_ustart, 0 },
	{ "w", cmd_write, 0 },
	{ "uinstall", cmd_uinstall, 0 },
};

void command_run(const char *line)
{
	for (unsigned i = 0; i < sizeof commands / sizeof commands[0]; i++) {
		const char *n = commands[i].name, *p = line;
		while (*n && *n == *p)
			n++, p++;
		if (*n || (*p && *p != ' '))
			continue;
		if (!commands[i].keeps_output)
			out_stop(0);
		commands[i].run(p);
		return;
	}
	reply("error: commands are read, info, set, config, on, off, dump, bootloader");
}
