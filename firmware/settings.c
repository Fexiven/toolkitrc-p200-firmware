/* Settings table and storage. The flash page is filled record by record and erased only when
 * it is full, which spreads the wear. */
#include "hw.h"
#include "flash.h"
#include "output.h"
#include "settings.h"

const struct setting setting_info[SETTINGS] = {
	[VOLTAGE]    = { "voltage", "Voltage", " mV", 100, 30000, 10, 5000, 0 },
	[CURRENT]    = { "current", "Current", " mA", 10, 10000, 10, 1000, 0 },
	[SOFT_OFF]   = { "soft_off", "", "", 0, 1, 1, 1, 0 },
	[RAMP_UP]    = { "ramp_up", "Ramp up", " V/s", 1, 50, 1, 25, 0 },
	[RAMP_DOWN]  = { "ramp_down", "Ramp down", " V/s", 1, 50, 1, 25, 0 },
	[MIN_INPUT]  = { "min_input", "Minimum input", " V", 70, 280, 1, 100, 1 },
	[BRIGHTNESS] = { "brightness", "Brightness", "", 1, 10, 1, 10, 0 },
	[SHORT_OFF]  = { "short_off", "Short protection", " s", 0, 20, 1, 5, 1 },
	[SOUND]      = { "sound", "Sound", "", 0, 5, 1, 3, 0 },
};
int32_t setting[SETTINGS];

/* A record holds all settings and a check word, 16 bit each. */
enum { WORDS = SETTINGS + 1, RECORDS = PAGE / (2 * WORDS) };

static int32_t saved[SETTINGS];

void setting_change(int i, int32_t by)
{
	int32_t v = setting[i] + by, min = setting_info[i].min, max = setting_info[i].max;
	setting[i] = v < min ? min : v > max ? max : v;
}

static uint32_t address(int record, int word) { return SAVED + 2 * (record * WORDS + word); }

static int is_blank(int record)
{
	for (int i = 0; i < WORDS; i++)
		if (R16(address(record, i)) != 0xFFFF)
			return 0;
	return 1;
}

static uint16_t check_word(const int32_t *v)
{
	uint32_t sum = SETTINGS;
	for (int i = 0; i < SETTINGS; i++)
		sum = sum * 31 + v[i];
	return sum ^ sum >> 16;
}

void settings_load(void)
{
	for (int i = 0; i < SETTINGS; i++)
		setting[i] = setting_info[i].initial;
	for (int r = 0; r < RECORDS && !is_blank(r); r++) {
		int32_t v[SETTINGS];
		int ok = 1;
		for (int i = 0; i < SETTINGS; i++) {
			v[i] = R16(address(r, i));
			if (v[i] < setting_info[i].min || v[i] > setting_info[i].max)
				ok = 0;
		}
		if (!ok || R16(address(r, SETTINGS)) != check_word(v))
			continue;
		for (int i = 0; i < SETTINGS; i++)
			setting[i] = v[i];
	}
	for (int i = 0; i < SETTINGS; i++)
		saved[i] = setting[i];
}

static void store(void)
{
	int r = 0;
	flash_unlock();
	while (r < RECORDS && !is_blank(r))
		r++;
	if (r == RECORDS) {
		flash_erase(SAVED);
		r = 0;
	}
	for (int i = 0; i < SETTINGS; i++) {
		saved[i] = setting[i];
		flash_put(address(r, i), saved[i]);
	}
	flash_put(address(r, SETTINGS), check_word(saved));
	FLASH_CR = 0x80; /* lock */
}

void settings_poll(void)
{
	static int32_t seen[SETTINGS];
	static uint32_t since;
	int unsaved = 0;
	for (int i = 0; i < SETTINGS; i++) {
		if (seen[i] != setting[i])
			since = uptime_ms;
		seen[i] = setting[i];
		unsaved |= saved[i] != setting[i];
	}
	if (unsaved && !out_state && uptime_ms - since >= 2000)
		store();
}
