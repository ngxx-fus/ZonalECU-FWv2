/********************************************************************************************************************************
 * @file system_stm32f1xx.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief System clock initialization (72 MHz HSE+PLL, APB1=36 MHz, APB2=72 MHz) and SysTick 1ms tick for STM32F103C8T6.
 ********************************************************************************************************************************/

#include <stdint.h>

#define REG32(addr)            (*(volatile uint32_t *)(addr))

#define RCC_BASE_ADDR          (0x40021000UL)
#define RCC_CR                 REG32(RCC_BASE_ADDR + 0x00UL)
#define RCC_CFGR               REG32(RCC_BASE_ADDR + 0x04UL)

#define FLASH_BASE_ADDR        (0x40022000UL)
#define FLASH_ACR              REG32(FLASH_BASE_ADDR + 0x00UL)

#define SYSTICK_BASE_ADDR      (0xE000E010UL)
#define SYST_CSR               REG32(SYSTICK_BASE_ADDR + 0x00UL)
#define SYST_RVR               REG32(SYSTICK_BASE_ADDR + 0x04UL)
#define SYST_CVR               REG32(SYSTICK_BASE_ADDR + 0x08UL)

#define HSE_STARTUP_TIMEOUT    (0x5000UL)

uint32_t g_stm_sysclk_hz = 72000000UL;
uint32_t g_stm_apb1_hz = 36000000UL;
static volatile uint32_t s_tick_ms = 0UL;

void SysTick_Handler(void) {
    s_tick_ms++;
}

uint32_t STM_TickGetMs(void) {
    return s_tick_ms;
}

void STM_DelayMs(uint32_t delay_ms) {
    uint32_t start = s_tick_ms;

    while ((s_tick_ms - start) < delay_ms) {
    }
}

void SystemInit(void) {
    uint32_t timeout = HSE_STARTUP_TIMEOUT;

    /* Enable HSE (8 MHz external crystal) */
    RCC_CR |= (1UL << 16);
    while ((0UL == (RCC_CR & (1UL << 17))) && (timeout > 0UL)) {
        timeout--;
    }

    if (0UL != (RCC_CR & (1UL << 17))) {
        /* Enable Prefetch Buffer + 2 Wait States for 72 MHz */
        FLASH_ACR = (FLASH_ACR & ~0x7UL) | 0x12UL;

        /* HCLK = SYSCLK, PCLK1 = HCLK/2 (36 MHz for bxCAN), PCLK2 = HCLK (72 MHz) */
        RCC_CFGR &= ~((0xFUL << 4) | (0x7UL << 8) | (0x7UL << 11) | (0xFUL << 18) | (1UL << 16));
        RCC_CFGR |= (0x4UL << 8) | (1UL << 16) | (0x7UL << 18); /* PPRE1=/2, PLLSRC=HSE, PLLMUL=x9 */

        RCC_CR |= (1UL << 24); /* PLLON */
        while (0UL == (RCC_CR & (1UL << 25))) {
        }

        RCC_CFGR = (RCC_CFGR & ~0x3UL) | 0x2UL; /* SW = PLL */
        while (0x8UL != (RCC_CFGR & 0xCUL)) {
        }

        g_stm_sysclk_hz = 72000000UL;
        g_stm_apb1_hz = 36000000UL;
    } else {
        /* Fallback to internal 8 MHz HSI if crystal fails */
        g_stm_sysclk_hz = 8000000UL;
        g_stm_apb1_hz = 8000000UL;
    }

    /* Configure SysTick for 1 ms tick */
    SYST_RVR = (g_stm_sysclk_hz / 1000UL) - 1UL;
    SYST_CVR = 0UL;
    SYST_CSR = 0x07UL; /* CLKSOURCE=CPU, TICKINT=1, ENABLE=1 */
}