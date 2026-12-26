/* Everything the user can adjust. To add a setting: one name here, one line in settings.c.
 * The menu, the PC commands and saving follow from the table. */
#pragma once
#include <stdint.h>

enum { VOLTAGE, CURRENT, SOFT_OFF, RAMP_UP, RAMP_DOWN, MIN_INPUT, BRIGHTNESS, SHORT_OFF, SOUND, SETTINGS };
enum { FIRST_IN_MENU = RAMP_UP }; /* voltage and current have their own knobs, soft off is only for the PC */

struct setting {
	const char *name, *label, *unit; /* PC name, menu text, menu unit */
	uint16_t min, max, step, initial;
	uint8_t decimals; /* of the value in the menu */
};
extern const struct setting setting_info[SETTINGS];
extern int32_t setting[SETTINGS];

void setting_change(int i, int32_t by); /* stays within the range */
void settings_load(void);
void settings_poll(void); /* saves changes while the output is off */
