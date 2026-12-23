/* Flash layout and writing. Erasing stops the CPU for up to 40 ms, so the output must be off.
 * Everything below APP (bootloader, factory settings, calibration) is refused. */
#pragma once
#include "hw.h"

#define APP          0x08009000u /* running app: 44 KB */
#define STAGE        0x08014000u /* update staging: 44 KB */
#define SLOT_BYTES   0xB000u
#define PAGE         0x400u
#define SAVED        0x0801FC00u /* last page: saved settings */

__attribute__((always_inline)) static inline int flash_allowed(uint32_t a)
{
	return a >= APP && a < FLASH_BASE + FLASH_BYTES;
}
__attribute__((always_inline)) static inline void flash_wait(void)
{
	while (FLASH_SR & 1)
		IWDG_KR = 0xAAAA;
}
__attribute__((always_inline)) static inline void flash_erase(uint32_t a)
{
	if (!flash_allowed(a))
		return;
	FLASH_CR = 2;
	FLASH_AR = a;
	FLASH_CR = 2 | 0x40;
	flash_wait();
	FLASH_CR = 0;
}
__attribute__((always_inline)) static inline void flash_put(uint32_t a, uint16_t v)
{
	if (!flash_allowed(a))
		return;
	FLASH_CR = 1;
	R16(a) = v;
	flash_wait();
	FLASH_CR = 0;
}
static inline void flash_unlock(void)
{
	if (FLASH_CR & 0x80) {
		FLASH_KEYR = 0x45670123;
		FLASH_KEYR = 0xCDEF89AB;
	}
	FLASH_SR = 0x34; /* clear old flags */
}
