/* ADC readings and their conversion to mV, mA and 0.1 C.
 * The ADC scans six channels forever, 126 us per round; DMA keeps the last eight rounds. */
#include "hw.h"
#include "measure.h"

struct measurement m;
int32_t iout_zero;
volatile uint16_t adc_buf[8][6];

void adc_stop(void)
{
	RCC_AHBENR |= 1;
	DMA_CCR1 = 0;
}

void adc_init(void)
{
	for (int p = 0; p < 4; p++)
		pin_mode(GPIOA, p, 0);
	pin_mode(GPIOB, 0, 0);
	pin_mode(GPIOB, 1, 0);
	ADC_SMPR1 = 0x00FFFFFF; /* 239.5 cycles; the factory calibration depends on it */
	ADC_SMPR2 = 0x3FFFFFFF;
	ADC_CR2 = 1;
	delay_ms(1);
	for (uint32_t bit = 8; bit >= 4; bit -= 4) { /* reset, then run calibration */
		ADC_CR2 |= bit;
		for (uint32_t i = 0; i < 100000 && (ADC_CR2 & bit); i++)
			;
	}
	adc_stop();
	DMA_CNDTR1 = 8 * 6;
	DMA_CPAR1 = 0x4001244C;
	DMA_CMAR1 = (uint32_t)adc_buf;
	DMA_CCR1 = 0x25A1;     /* 16 bit, circular, memory increment, high priority */
	ADC_CR1 = 1u << 8;     /* scan */
	ADC_SQR1 = 5u << 20;   /* six channels: 0, 1, 2, 3, 8, 9 */
	ADC_SQR3 = 0 | 1 << 5 | 2 << 10 | 3 << 15 | 8 << 20 | 9 << 25;
	ADC_CR2 = 1 | 2 | 1u << 8 | 7u << 17 | 1u << 20 | 1u << 22; /* continuous, DMA, go */
	delay_ms(3); /* fill the buffer */
}

int adc_running(void)
{
	static uint8_t missed;
	missed = DMA_ISR & 2 ? 0 : missed + 1; /* buffer filled again since the last call */
	DMA_IFCR = 2;
	return missed < 5;
}

int32_t adc_sum8(int col)
{
	int32_t sum = 0;
	for (int i = 0; i < 8; i++)
		sum += adc_buf[i][col];
	return sum;
}

static int32_t ratio(int32_t a, int32_t b) { return b ? a / b : 0; }

/* log2 of v > 0, 16 fractional bits */
static int32_t log2_q16(uint32_t v)
{
	int e = 31 - __builtin_clz(v);
	uint32_t x = v << (31 - e); /* 1.0 <= x < 2.0, 31 fractional bits */
	int32_t res = e << 16;
	for (int bit = 15; bit >= 0; bit--) {
		uint64_t sq = (uint64_t)x * x;
		if (sq >> 63) {
			res |= 1 << bit;
			x = sq >> 32;
		} else {
			x = sq >> 31;
		}
	}
	return res;
}
/* T = 845.77 - 249.4 ln(R/1000), in 0.1 C, computed with log2 */
int32_t ntc_temp(int32_t sum)
{
	int32_t mv = sum * 375 / 4096;
	if (mv < 1)
		return 9999;
	int32_t ohm = mv * 36000 / (5000 - mv);
	return (int32_t)((25686 - ((int64_t)1729 * log2_q16(ohm) >> 16)) / 10);
}

int calibrated(void) { return R16(CALIB + 0xC) == 0x5AC5; }

/* Calibration gain of a voltage or current column, including the user's trim. */
static int32_t gain(int col)
{
	static const uint8_t trim_at[4] = { 0, 0x2E, 0x30, 0x32 };
	int32_t g = R16(CALIB + 2 * col);
	if (col < 2)
		g -= R16(CALIB + 8 + 2 * col);
	if (col && R16(FACTORY_TRIM + 0x10) == 0x5AC3)
		g += (int16_t)R16(FACTORY_TRIM + trim_at[col]);
	return g;
}

/* ADC sum to mA (I_IN, I_OUT) or mV (V_IN, V_OUT). Needs calibration data. */
int32_t scaled(int col, int32_t sum)
{
	if (col >= V_IN)
		return ratio(sum * 16384, gain(col));
	int32_t ma = ratio((sum - R16(CALIB + 8 + 2 * col)) * 5000, gain(col));
	return col == I_OUT ? ma - iout_zero : ma;
}

/* The other way round, as a single ADC reading, for the fast limits. */
int32_t adc_limit(int col, int32_t value)
{
	if (col >= V_IN)
		return value * (gain(col) / 8) / 16384;
	return (R16(CALIB + 8 + 2 * col) + value * gain(col) / 5000) / 8;
}

/* Average over about a quarter of a second that follows real changes at once. The state has
 * 8 fractional bits. */
static int32_t steady(int32_t *state, int32_t now, int32_t change)
{
	int32_t diff = now * 256 - *state;
	if (diff > change * 256 || diff < -change * 256)
		*state = now * 256;
	else
		*state += diff / 256;
	return (*state + 128) >> 8;
}

void measure(void)
{
	static int32_t vin, vout, iin, iout;
	m.vin = steady(&vin, scaled(V_IN, adc_sum8(V_IN)), 100);
	m.vout = steady(&vout, scaled(V_OUT, adc_sum8(V_OUT)), 50);
	m.iin = steady(&iin, scaled(I_IN, adc_sum8(I_IN)), 200);
	m.iout = steady(&iout, scaled(I_OUT, adc_sum8(I_OUT)), 20);
	m.temp = ntc_temp(adc_sum8(TEMP));
}
