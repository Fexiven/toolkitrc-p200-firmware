#include "hw.h"

uint32_t clock_mhz, uptime_ms;
int hse_ok;

void wdt_feed(void) { IWDG_KR = 0xAAAA; }

void pin_mode(uint32_t port, int pin, uint32_t mode)
{
	volatile uint32_t *cr = (volatile uint32_t *)(port + (pin > 7 ? 4 : 0));
	int sh = (pin & 7) * 4;
	*cr = (*cr & ~(0xFu << sh)) | (mode << sh);
}

void delay_ms(uint32_t ms)
{
	while (ms)
		if (SYST_CSR & (1u << 16)) {
			ms--;
			uptime_ms++;
			wdt_feed();
		}
}

void clock_init(void)
{
	RCC_CR |= 1;
	while (!(RCC_CR & 2))
		;
	RCC_CFGR &= ~3u; /* the bootloader may have left the PLL running */
	while (RCC_CFGR & 0xC)
		;
	RCC_CR &= ~(1u << 24);
	while (RCC_CR & (1u << 25))
		;
	RCC_CR |= 1u << 16;
	for (uint32_t i = 0; i < 200000 && !(RCC_CR & (1u << 17)); i++)
		;
	hse_ok = (RCC_CR >> 17) & 1;
	FLASH_ACR = 0x12;
	/* APB1 /2, ADC /6; HSE x9 = 72 MHz, USB /1.5. Fallback HSI/2 x12 = 48 MHz, USB /1. */
	uint32_t cfg = (4u << 8) | (2u << 14);
	cfg |= hse_ok ? (1u << 16) | (7u << 18) : (10u << 18) | (1u << 22);
	clock_mhz = hse_ok ? 72 : 48;
	RCC_CFGR = cfg;
	RCC_CR |= 1u << 24;
	while (!(RCC_CR & (1u << 25)))
		;
	RCC_CFGR = cfg | 2;
	while ((RCC_CFGR & 0xC) != 8)
		;
	SYST_RVR = clock_mhz * 1000 - 1;
	SYST_CVR = 0;
	SYST_CSR = 5;
}
