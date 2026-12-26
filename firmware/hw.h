/* Chip registers, flash layout and basic helpers. */
#pragma once
#include <stdint.h>

#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))

#define RCC_CR       R32(0x40021000)
#define RCC_CFGR     R32(0x40021004)
#define RCC_APB2RSTR R32(0x4002100C)
#define RCC_APB1RSTR R32(0x40021010)
#define RCC_APB2ENR  R32(0x40021018)
#define RCC_APB1ENR  R32(0x4002101C)
#define FLASH_ACR    R32(0x40022000)
#define FLASH_KEYR   R32(0x40022004)
#define FLASH_SR     R32(0x4002200C)
#define FLASH_CR     R32(0x40022010)
#define FLASH_AR     R32(0x40022014)
#define FLASH_OBR    R32(0x4002201C)
#define FLASH_WRPR   R32(0x40022020)
#define AFIO_MAPR    R32(0x40010004)
#define GPIOA        0x40010800u
#define GPIOB        0x40010C00u
#define GPIOC        0x40011000u
#define IDR(p)       R32((p) + 0x08)
#define BSRR(p)      R32((p) + 0x10)
#define BRR(p)       R32((p) + 0x14)
#define IWDG_KR      R32(0x40003000)
#define IWDG_PR      R32(0x40003004)
#define IWDG_RLR     R32(0x40003008)
#define RCC_AHBENR   R32(0x40021014)
#define DMA_ISR      R32(0x40020000)
#define DMA_IFCR     R32(0x40020004)
#define DMA_CCR1     R32(0x40020008)
#define DMA_CNDTR1   R32(0x4002000C)
#define DMA_CPAR1    R32(0x40020010)
#define DMA_CMAR1    R32(0x40020014)
#define DMA_CCR7     R32(0x40020080)
#define DMA_CNDTR7   R32(0x40020084)
#define DMA_CPAR7    R32(0x40020088)
#define DMA_CMAR7    R32(0x4002008C)
#define ADC_CR1      R32(0x40012404)
#define ADC_SR       R32(0x40012400)
#define ADC_CR2      R32(0x40012408)
#define ADC_SMPR1    R32(0x4001240C)
#define ADC_SMPR2    R32(0x40012410)
#define ADC_SQR1     R32(0x4001242C)
#define ADC_SQR3     R32(0x40012434)
#define ADC_DR       R32(0x4001244C)
#define SPI_CR1      R32(0x40013000)
#define SPI_CR2      R32(0x40013004)
#define SPI_SR       R32(0x40013008)
#define SPI_DR       R32(0x4001300C)
#define TIM1_CR1     R32(0x40012C00)
#define TIM1_DIER    R32(0x40012C0C)
#define TIM1_SR      R32(0x40012C10)
#define TIM1_EGR     R32(0x40012C14)
#define TIM1_CCMR1   R32(0x40012C18)
#define TIM1_CCER    R32(0x40012C20)
#define TIM1_PSC     R32(0x40012C28)
#define TIM1_ARR     R32(0x40012C2C)
#define TIM1_CCR1    R32(0x40012C34)
#define TIM1_CCR2    R32(0x40012C38)
#define TIM1_BDTR    R32(0x40012C44)
#define TIM2_CR1     R32(0x40000000)
#define TIM2_CCMR1   R32(0x40000018)
#define TIM2_CCER    R32(0x40000020)
#define TIM2_PSC     R32(0x40000028)
#define TIM2_ARR     R32(0x4000002C)
#define TIM2_CCR2    R32(0x40000038)
#define TIM4_CR1     R32(0x40000800)
#define TIM4_CCMR2   R32(0x4000081C)
#define TIM4_CCER    R32(0x40000820)
#define TIM4_PSC     R32(0x40000828)
#define TIM4_ARR     R32(0x4000082C)
#define TIM4_CCR3    R32(0x4000083C)
#define TIM4_CCR4    R32(0x40000840)
#define TIM4_DIER    R32(0x4000080C)
#define SYST_CSR     R32(0xE000E010)
#define SYST_RVR     R32(0xE000E014)
#define SYST_CVR     R32(0xE000E018)
#define SCB_VTOR     R32(0xE000ED08)
#define SCB_AIRCR    R32(0xE000ED0C)

#define USB_EPR(n)   R32(0x40005C00 + 4 * (n))
#define USB_CNTR     R32(0x40005C40)
#define USB_ISTR     R32(0x40005C44)
#define USB_FNR      R32(0x40005C48)
#define USB_DADDR    R32(0x40005C4C)
#define USB_BTABLE   R32(0x40005C50)
/* Packet memory: 16-bit words at 32-bit spacing. `o` is the USB-side byte offset. */
#define PMA(o)       R32(0x40006000 + 2 * (o))

#define FLASH_BASE   0x08000000u
#define FLASH_BYTES  0x20000u
#define FACTORY_TRIM 0x08008600u
#define CALIB        0x08008800u

extern uint32_t clock_mhz, uptime_ms;
extern int hse_ok;

void wdt_feed(void);
void pin_mode(uint32_t port, int pin, uint32_t mode); /* mode = CNF:MODE bits of the port register */
void clock_init(void);
void delay_ms(uint32_t ms); /* blocks; only for startup and shutdown */

/* In main.c: everything that must keep running. Call it in every loop that takes time. */
void service(void);
void wait_ms(uint32_t ms); /* like delay_ms, but calls service() */
