/* Tones on the beeper, PB8. The pin switches at 25 kHz, above hearing, and the on-time follows the
 * sound wave: TIM4 channel 3, on the timer of the fan. DMA loads a sample in every period from a
 * ring that sound_poll() keeps filled. A note starts like a struck bell and fades; notes overlap. */
#include "hw.h"
#include "settings.h"
#include "sound.h"

enum { RATE = 25000, RING = 256, VOICES = 4 };
enum { UNIT = 1 << 16, QUIET = 16 * UNIT }; /* amplitudes in 1/65536 timer counts */

/* A voice is a resonator: next = turn * last - fade * before, with factors in 1/2^28 */
#define ONE 268435456.0
#define FADE 0.999 /* per sample: down to 1/e in 0.04 s */
#define ANGLE(hz) (6.283185307 * (hz) / RATE)
#define PARTIAL(hz, part, ms) \
	{ 2 * FADE * ONE * __builtin_cos(ANGLE(hz)), (part) * ONE * __builtin_sin(ANGLE(hz)), (ms) * (RATE / 1000) }
/* The overtone keeps low notes audible: small beepers are weak below about 1 kHz. */
#define NOTE(hz, ms) PARTIAL(hz, 1, 0), PARTIAL(2 * (hz), 0.5, ms)
#define LOW  NOTE(587, 80)
#define HIGH NOTE(880, 80)

static const struct note {
	int32_t turn, start;
	uint32_t wait; /* samples until the next note */
} sounds[][7] = { /* high = on, low = off; two = notice, three = fault */
	[SOUND_POWER_ON]  = { LOW, HIGH },
	[SOUND_POWER_OFF] = { HIGH, LOW },
	[SOUND_START]     = { HIGH },
	[SOUND_STOP]      = { LOW },
	[SOUND_REFUSED]   = { LOW, LOW },
	[SOUND_LIMIT]     = { HIGH, HIGH },
	[SOUND_FAULT]     = { HIGH, HIGH, HIGH },
};
static const uint16_t volume[] = { 0, 200, 450, 900, 1500, 2400 }; /* timer counts, of 2880: the loudest is clipped to a square */

static const struct note *next; /* 0 = silent */
static uint32_t wait;
static struct { int32_t turn, last, before; } voice[VOICES];
static int32_t level, middle; /* the wave swings around the middle, which fades too: no current when silent */
static uint16_t ring[RING];
static uint32_t filled;

void sound_init(void)
{
	TIM4_CCR3 = 0;
	TIM4_CCMR2 |= 0x68;
	TIM4_CCER |= 0x100;
	TIM4_DIER = 1u << 8; /* DMA at every period */
	DMA_CPAR7 = 0x4000083C;
	DMA_CMAR7 = (uint32_t)ring;
	pin_mode(GPIOB, 8, 0xB);
}

void sound_play(int sound)
{
	if (!setting[SOUND])
		return;
	if (!next) {
		for (int i = 0; i < RING; i++)
			ring[i] = 0;
		filled = 64; /* starts with 2.5 ms of silence */
		DMA_CNDTR7 = RING;
		DMA_CCR7 = 0x05B1; /* 16 bit, circular, memory increment, to the timer */
	}
	next = sounds[sound];
	wait = 0;
}

int sound_playing(void) { return next != 0; }

static int32_t times(int32_t v, int32_t factor) { return (int64_t)v * factor >> 28; }

static uint32_t sample(void)
{
	static uint8_t v;
	for (; !wait && next->turn; next++) {
		int32_t loud = volume[setting[SOUND]] * UNIT;
		voice[v].turn = next->turn;
		voice[v].last = 0;
		voice[v].before = -times(loud, next->start);
		v = (v + 1) % VOICES;
		level += loud / 4 * 3; /* two partials swing 1.5 times as far as one */
		wait = next->wait;
	}
	if (wait)
		wait--;
	level = times(level, FADE * ONE);
	int32_t half = TIM4_ARR / 2 * UNIT;
	middle += ((level < half ? level : half) - middle) / 64;
	int32_t sum = middle;
	for (int i = 0; i < VOICES; i++) {
		int32_t y = times(voice[i].last, voice[i].turn) - times(voice[i].before, FADE * FADE * ONE);
		voice[i].before = voice[i].last;
		voice[i].last = y;
		sum += y;
	}
	sum /= UNIT;
	return sum < 0 ? 0 : sum > (int32_t)TIM4_ARR ? TIM4_ARR : (uint32_t)sum;
}

void sound_poll(void)
{
	for (int i = 0; next && i < 32 && filled != (RING - DMA_CNDTR7) % RING; i++) {
		ring[filled] = sample();
		filled = (filled + 1) % RING;
		if (!next->turn && level < QUIET) {
			DMA_CCR7 = 0;
			TIM4_CCR3 = 0;
			next = 0;
		}
	}
}
