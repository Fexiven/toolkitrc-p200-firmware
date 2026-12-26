/* Tones on the beeper. */
#pragma once

enum { SOUND_POWER_ON, SOUND_POWER_OFF, SOUND_START, SOUND_STOP, SOUND_REFUSED, SOUND_LIMIT, SOUND_FAULT };

void sound_init(void); /* after fan_init(), which starts the timer */
void sound_play(int sound);
int sound_playing(void);
void sound_poll(void);
