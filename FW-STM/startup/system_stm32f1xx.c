/********************************************************************************************************************************
 * @file system_stm32f1xx.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief System clock initialization (72 MHz HSE+PLL, APB1=36 MHz, APB2=72 MHz) and SysTick 1ms tick for STM32F103C8T6.
 ********************************************************************************************************************************/

#include "stm32f1xx.h"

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
#define STM_HSI_HZ             (8000000UL)
#define STM_HSE_HZ             (8000000UL)

uint32_t SystemCoreClock = STM_HSI_HZ;
const uint8_t AHBPrescTable[16U] = {0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U, 2U, 3U, 4U, 6U, 7U, 8U, 9U};
const uint8_t APBPrescTable[8U] = {0U, 0U, 0U, 0U, 1U, 2U, 3U, 4U};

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

void SystemCoreClockUpdate(void) {
    const uint32_t cfgr = RCC->CFGR;
    uint32_t clock_hz = STM_HSI_HZ;

    switch (cfgr & RCC_CFGR_SWS) {
        case RCC_CFGR_SWS_HSE:
            clock_hz = STM_HSE_HZ;
            break;
        case RCC_CFGR_SWS_PLL: {
            const uint32_t pll_mul_bits = (cfgr & RCC_CFGR_PLLMULL) >> RCC_CFGR_PLLMULL_Pos;
            const uint32_t pll_mul = (pll_mul_bits < 14U) ? pll_mul_bits + 2U : 16U;
            if (0U == (cfgr & RCC_CFGR_PLLSRC)) {
                clock_hz = STM_HSI_HZ / 2U;
            } else {
                clock_hz = STM_HSE_HZ >> ((cfgr & RCC_CFGR_PLLXTPRE) >> RCC_CFGR_PLLXTPRE_Pos);
            }
            clock_hz *= pll_mul;
            break;
        }
        default:
            break;
    }

    SystemCoreClock = clock_hz >> AHBPrescTable[(cfgr & RCC_CFGR_HPRE) >> RCC_CFGR_HPRE_Pos];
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
    }

    /* If HSE failed, the reset clock source is the internal 8 MHz HSI. */
    SystemCoreClockUpdate();
    g_stm_sysclk_hz = SystemCoreClock;
    g_stm_apb1_hz = SystemCoreClock >> APBPrescTable[(RCC->CFGR & RCC_CFGR_PPRE1) >> RCC_CFGR_PPRE1_Pos];

    /* Configure SysTick for 1 ms tick */
    SYST_RVR = (g_stm_sysclk_hz / 1000UL) - 1UL;
    SYST_CVR = 0UL;
    SYST_CSR = 0x07UL; /* CLKSOURCE=CPU, TICKINT=1, ENABLE=1 */
}