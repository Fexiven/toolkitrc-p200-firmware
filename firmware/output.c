/* Buck-boost converter: power stage, regulation and protections.
 *
 * PA8/PA9 = upper switches (input/output side), PB13/PB14 = lower switches, PB12 = enable.
 * Below the input voltage only the input side switches, above it only the output side; the
 * upper switch of the other side stays on. The timer adds no dead time and the gate driver
 * type is undocumented, so keep the switch pattern as it is. docs/hardware.md has the details. */
#include "hw.h"
#include "measure.h"
#include "output.h"
#include "panel.h"
#include "settings.h"
#include "sound.h"
#include "usb.h"
#include "usbc.h"

enum { PERIOD = 360, FRAC = 16 };       /* 200 kHz; on-times are kept in 1/16 counts */
enum { MIN_ON = 30, MIN_OFF = 25, MAX_PERIOD = 9000 }; /* the drivers swallow pulses below about 18 */
enum { REFRESH = 1000 * PERIOD };       /* an upper switch opens at least every 5 ms */

enum { VIN_MAX = 30200 };                        /* mV */
enum { AC_POWER = 100000, DC_POWER = 210000, USBC_MAX = 65000 }; /* mW */
enum { FAST_MA = 14000, MAX_MA = 11500, REVERSE_MA = -500 };
enum { VOUT_MAX = 30000 };
enum { RETRIES = 50 };                  /* fast overcurrent events in a row */
/* mV per ms, like the ramp settings. Ramping down returns the energy of the output capacitors
 * to the input. When that raises the input voltage by VIN_RISE, the ramp slows down. */
enum { RAMP_DOWN_SLOW = 2, RAMP_CC = 3 };
enum { VIN_RISE = 1000 };
/* A limited output that stays below this for the time in the setting is shorted. Empty capacitors
 * and starting motors look the same at first. */
enum { SHORT_MV = 500 };
enum { EMPTY = 500, BACKFEED_MA = -300 }; /* ends the ramp down when switching off */

uint8_t out_state;
uint8_t out_limit;
uint32_t out_ms;
static int64_t energy;     /* uW ms */
int32_t out_drive;
const char *out_message;
static int32_t out_ref;    /* where the voltage should be now, moves to the target */
static int32_t vin_smooth, vin_idle; /* filtered; before the output was switched on */
static uint8_t out_by_pc;  /* switched on over USB: stop when USB goes away */
static uint32_t out_since; /* start of the present phase */
static uint8_t ending;     /* ramping down before switching off */

/* ---- PWM ---- */
static volatile struct {
	uint32_t period, on1, on2; /* on-times of the upper switches in 1/16 counts */
} pwm;
static volatile uint16_t fast_max[6]; /* single-reading limits per ADC column */
static volatile uint8_t fast_trip;    /* ADC column that went over its limit */

/* Every PWM period. Checks one stored ADC round, then sets the next period. The fraction of
 * the on-time is spread over 16 periods. An upper switch that stays on opens for MIN_OFF
 * every 5 ms to recharge its driver. */
__attribute__((section(".ramcode"))) void tim1_update_irq(void)
{
	static uint32_t round, elapsed, acc1, acc2;
	TIM1_SR = 0;
	const volatile uint16_t *a = adc_buf[round++ & 7];
	if (a[I_OUT] > fast_max[I_OUT]) fast_trip = I_OUT;
	if (a[V_IN] > fast_max[V_IN]) fast_trip = V_IN;
	if (a[V_OUT] > fast_max[V_OUT]) fast_trip = V_OUT;
	if (fast_trip) { /* both lower switches on: input and output are disconnected */
		TIM1_CCR1 = 0;
		TIM1_CCR2 = 0;
		return;
	}
	uint32_t n = pwm.period;
	acc1 = acc1 % FRAC + pwm.on1;
	acc2 = acc2 % FRAC + pwm.on2;
	uint32_t c1 = acc1 / FRAC, c2 = acc2 / FRAC;
	elapsed += n;
	if (elapsed >= REFRESH) {
		elapsed = 0;
		if (c1 >= n) c1 = n - MIN_OFF;
		if (c2 >= n) c2 = n - MIN_OFF;
	}
	TIM1_ARR = n - 1;
	TIM1_CCR1 = c1;
	TIM1_CCR2 = c2;
}

static int32_t limit(int32_t v, int32_t lo, int32_t hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* Set the switch pattern for an ideal output voltage. The period is as long as MIN_ON and MIN_OFF
 * require, which matters at very low voltages and close to the input voltage. */
static void pwm_set(int32_t vout, int32_t vin)
{
	uint32_t low = vout < vin ? vout : vin, high = vout < vin ? vin : vout;
	int32_t for_on = MIN_ON * high / low, for_off = high > low ? MIN_OFF * high / (high - low) : MAX_PERIOD;
	uint32_t n = limit(for_on > for_off ? for_on : for_off, PERIOD, MAX_PERIOD);
	uint32_t on = limit(low * n / high * FRAC + low * n % high * FRAC / high, 0, (n - MIN_OFF) * FRAC);
	__asm__ volatile("cpsid i");
	pwm.period = n;
	pwm.on1 = vout < vin ? on : n * FRAC;
	pwm.on2 = vout < vin ? n * FRAC : on;
	__asm__ volatile("cpsie i");
}

/* Off state: both lower switches closed, both upper switches open. It is held all the time,
 * because the output floats up to about 1 V when the switches are not driven. */
static void stage_off(void)
{
	__asm__ volatile("cpsid i");
	TIM1_CCR1 = 0;
	TIM1_CCR2 = 0;
}

static void stage_init(void)
{
	BRR(GPIOB) = 1u << 12; /* disabled until the pins have their levels */
	pin_mode(GPIOB, 12, 0x2);
	RCC_APB2ENR |= 1u << 11;
	RCC_APB2RSTR |= 1u << 11;
	RCC_APB2RSTR &= ~(1u << 11);
	TIM1_PSC = 0;
	TIM1_ARR = PERIOD - 1;
	TIM1_CCR1 = 0;
	TIM1_CCR2 = 0;
	TIM1_CCMR1 = 0x6868; /* PWM mode 1, preloaded */
	TIM1_CCER = 0x0055;  /* both channels with complements, active high */
	TIM1_EGR = 1;
	TIM1_CR1 = 0x81;
	TIM1_BDTR = 0x8000;
	TIM1_SR = 0;
	TIM1_DIER = 1;
	R32(0xE000E280) = 1u << 25;
	R32(0xE000E100) = 1u << 25;
	pin_mode(GPIOA, 8, 0xB);
	pin_mode(GPIOA, 9, 0xB);
	pin_mode(GPIOB, 13, 0xB);
	pin_mode(GPIOB, 14, 0xB);
	BSRR(GPIOB) = 1u << 12;
}

/* ---- control ---- */
void out_stop(const char *why)
{
	if (!out_state)
		return;
	stage_off();
	out_state = 0;
	ending = 0;
	out_message = why;
	if (why)
		sound_play(SOUND_FAULT);
}

/* Normal switch-off: bring the voltage down first, so nothing is left on the terminals. */
void out_off(void)
{
	if (out_is_on())
		sound_play(SOUND_STOP);
	if (out_state != 2 || !setting[SOFT_OFF]) {
		out_stop(0);
		return;
	}
	ending = 1;
	out_since = uptime_ms;
}

int out_is_on(void) { return out_state && !ending; }

int out_on_ac(void) { return !(IDR(GPIOA) & 1u << 14); }

void out_init(void)
{
	BSRR(GPIOA) = 1u << 14; /* pull-up; the AC module pulls it low */
	pin_mode(GPIOA, 14, 0x8);
	delay_ms(1);
	if (out_on_ac())
		BSRR(GPIOB) = 1u << 15;
	else
		BRR(GPIOB) = 1u << 15;
	pin_mode(GPIOB, 15, 0x2);
	stage_init();
}

/* The AC module also has to supply the USB-C port. */
int32_t out_max_power(void)
{
	return out_on_ac() ? AC_POWER - limit(usbc_mv * usbc_ma / 1000, 0, USBC_MAX) : DC_POWER;
}

void out_start(int by_pc)
{
	ending = 0;
	if (out_state)
		return;
	out_message = 0;
	int32_t vin = scaled(V_IN, adc_sum8(V_IN)), vout = scaled(V_OUT, adc_sum8(V_OUT));
	if (!calibrated()) out_message = "NO CALIBRATION";
	else if (!powered) out_message = "POWER IS OFF";
	else if (vin < setting[MIN_INPUT] * 100) out_message = "INPUT TOO LOW";
	else if (vin > VIN_MAX) out_message = "INPUT TOO HIGH";
	else if (vout > VOUT_MAX + 1000) out_message = "OUTPUT HAS VOLTS";
	sound_play(out_message ? SOUND_REFUSED : SOUND_START);
	if (out_message)
		return;

	fast_max[I_OUT] = adc_limit(I_OUT, FAST_MA);
	fast_max[V_IN] = adc_limit(V_IN, VIN_MAX + 500);
	fast_max[V_OUT] = adc_limit(V_OUT, vout + 1000);
	fast_trip = 0;
	out_by_pc = by_pc;
	out_ms = energy = 0;
	out_since = uptime_ms;
	out_state = 1;
}

/* Under load the drive is above the reference to make up for losses. The output rises to the
 * drive voltage for a moment when the load is removed. */
static int32_t highest_vout(void) { return out_drive > out_ref ? out_drive : out_ref; }

/* Continue from the voltage that is on the output now. */
static void restart_from(int32_t vout)
{
	out_ref = limit(vout, 0, VOUT_MAX);
	out_drive = out_ref;
	fast_max[V_OUT] = adc_limit(V_OUT, highest_vout() + 1000);
}

/* Returns why the output must stop, or 0. */
static const char *protection(int32_t iout, int32_t vin, int32_t vout)
{
	static uint32_t last_trip;
	static uint8_t trips, over, reverse;

	if (fast_trip == V_IN) return "INPUT TOO HIGH";
	if (fast_trip == V_OUT) return "OVERVOLTAGE";
	if (fast_trip == I_OUT) { /* start again from here, under current control */
		trips = uptime_ms - last_trip < 100 ? trips + 1 : 0;
		if (trips > RETRIES) return "OVERCURRENT";
		last_trip = uptime_ms;
		restart_from(vout);
		out_limit = LIMIT_CURRENT;
		pwm_set(out_drive, vin);
		fast_trip = 0;
	}
	if (!adc_running()) return "NO MEASUREMENT";
	if (!powered) return "POWER IS OFF";
	if (out_by_pc && !usb_ready) return "USB LOST";
	over = iout > MAX_MA ? over + 1 : 0;
	if (over > 100) return "OVERCURRENT"; /* the current limit had 100 ms to act */
	reverse = iout < REVERSE_MA || scaled(I_IN, adc_sum8(I_IN)) < REVERSE_MA ? reverse + 1 : 0;
	if (reverse > 10) return "REVERSE CURRENT";
	if (vin > VIN_MAX) return "INPUT TOO HIGH";
	if (vin < setting[MIN_INPUT] * 100) return "INPUT TOO LOW";
	if (vout > (out_state == 2 ? highest_vout() : VOUT_MAX + 1000) + 700) return "OVERVOLTAGE";
	if (ntc_temp(adc_sum8(TEMP)) > 700) return "TOO HOT";
	return 0;
}

/* One regulation step. Returns the correction of the drive voltage in mV. */
static int32_t regulate(int32_t iout, int32_t vin, int32_t vout)
{
	static uint32_t limited;
	int32_t ma = setting[CURRENT], by_power = out_max_power() * 1000 / (vout > 1000 ? vout : 1000);
	int kind = by_power < ma ? LIMIT_POWER : LIMIT_CURRENT;
	if (by_power < ma)
		ma = by_power;
	int32_t excess = iout - ma, want = ending ? 0 : setting[VOLTAGE];

	if (excess > 3 || (out_limit && excess > -5 && vout <= want + 20)) {
		/* The reference follows the output meanwhile, so the voltage comes back at the
		 * normal ramp speed when the load goes away. The gain suits loads of 0.1 ohm. */
		out_ref = limit(vout, 0, VOUT_MAX);
		out_limit = kind;
		limited = uptime_ms;
		return excess > 3 ? -1 - excess / 20 : 0;
	}
	if (uptime_ms - limited > 200)
		out_limit = 0;
	/* gently upwards while the current limit is near */
	int32_t up = out_limit && setting[RAMP_UP] > RAMP_CC ? RAMP_CC : setting[RAMP_UP];
	int32_t down = vin > vin_idle + VIN_RISE && setting[RAMP_DOWN] > RAMP_DOWN_SLOW ? RAMP_DOWN_SLOW : setting[RAMP_DOWN];
	int32_t err = out_ref - vout, ramp = limit(want - out_ref, -down, up);
	out_ref += ramp;
	return ramp + (err > 2 || err < -2 ? err / 8 + (err > 0 ? 1 : -1) : 0);
}

int32_t out_mwh(void) { return energy / 3600000000; }

/* Called from service(); works once per millisecond. */
void out_poll(void)
{
	static uint32_t checked, good, not_short;
	if (!out_state || uptime_ms == checked)
		return;
	uint32_t elapsed = uptime_ms - checked;
	checked = uptime_ms;

	int32_t iout = scaled(I_OUT, adc_sum8(I_OUT));
	int32_t vin = scaled(V_IN, adc_sum8(V_IN)), vout = scaled(V_OUT, adc_sum8(V_OUT));
	const char *why = protection(iout, vin, vout);
	if (why) {
		out_stop(why);
		return;
	}
	if (out_state == 1) { /* 50 ms in the off state, then start at the voltage already there */
		if (uptime_ms - out_since < 50)
			return;
		iout_zero = limit(iout_zero + m.iout, -50, 50); /* nothing flows in the off state */
		vin_smooth = vin_idle = vin;
		out_limit = 0;
		restart_from(vout);
		out_state = 2;
		good = not_short = uptime_ms;
		pwm_set(out_drive, vin); /* enables the interrupt, which loads both channels together */
		return;
	}
	out_ms += elapsed;
	energy += (int64_t)iout * vout * elapsed;
	if (ending) {
		/* a source on the output, such as a battery, pushes current back */
		static uint8_t backfeed;
		backfeed = iout < BACKFEED_MA ? backfeed + 1 : 0;
		if (vout < EMPTY || backfeed >= 3 || uptime_ms - out_since > 30000) {
			backfeed = 0;
			out_stop(0);
			return;
		}
	}
	vin_smooth += (vin - vin_smooth) / 8;
	out_drive += regulate(iout, vin, vout);
	/* Never far from the reference, so a wrong reading cannot run away. */
	out_drive = limit(out_drive, out_limit ? 0 : out_ref - 1500, out_ref + 1500);
	if (out_drive < 20)
		out_drive = 20;
	fast_max[V_OUT] = adc_limit(V_OUT, highest_vout() + 1000);
	pwm_set(out_drive, vin_smooth);

	static uint32_t last_limit = -2000u; /* one sound, even when the limit comes and goes */
	if (out_limit) {
		if (uptime_ms - last_limit > 2000)
			sound_play(SOUND_LIMIT);
		last_limit = uptime_ms;
	}
	if (out_limit || out_ref - vout < 300 + out_ref / 20)
		good = uptime_ms;
	else if (uptime_ms - good > 100)
		out_stop("OUTPUT TOO LOW");

	/* half of the target: low target voltages are no short */
	if (!setting[SHORT_OFF] || !out_limit || vout >= SHORT_MV || vout >= setting[VOLTAGE] / 2)
		not_short = uptime_ms;
	else if (uptime_ms - not_short > (uint32_t)setting[SHORT_OFF] * 100)
		out_stop("SHORT CIRCUIT");
}
