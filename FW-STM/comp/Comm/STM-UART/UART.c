/********************************************************************************************************************************
 * @file UART.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief Bare-metal USART1 driver (PA9 TX / PA10 RX) for STM32F103C8T6.
 ********************************************************************************************************************************/

#include "UART.h"

#define REG32(addr)         (*(volatile uint32_t *)(addr))

#define RCC_APB2ENR         REG32(0x40021018UL)
#define GPIOA_CRH           REG32(0x40010804UL)

#define USART1_BASE_ADDR    (0x40013800UL)
#define USART1_SR           REG32(USART1_BASE_ADDR + 0x00UL)
#define USART1_DR           REG32(USART1_BASE_ADDR + 0x04UL)
#define USART1_BRR          REG32(USART1_BASE_ADDR + 0x08UL)
#define USART1_CR1          REG32(USART1_BASE_ADDR + 0x0CUL)

extern uint32_t g_stm_sysclk_hz;

static void prv_uart_putc(char ch) {
    while (0UL == (USART1_SR & (1UL << 7))) { /* Wait for TXE */
    }
    USART1_DR = (uint8_t)ch;
}

ze_err_t ZE_UART_Init(IN uint32_t baudrate) {
    if (0U == baudrate) {
        return ZE_ERR_INVALID_ARG;
    }

    /* Enable GPIOA (bit 2), AFIO (bit 0), and USART1 (bit 14) clocks on APB2 */
    RCC_APB2ENR |= (1UL << 0) | (1UL << 2) | (1UL << 14);

    /* PA9 (TX): Alternate Function Push-Pull 50 MHz (0xB) in CRH bits [7:4] */
    /* PA10 (RX): Floating Input (0x4) in CRH bits [11:8] */
    GPIOA_CRH = (GPIOA_CRH & ~0x00000FF0UL) | 0x000004B0UL;

    /* APB2 clock equals SYSCLK (72 MHz or 8 MHz HSI fallback) */
    USART1_BRR = (g_stm_sysclk_hz + (baudrate / 2U)) / baudrate;
    USART1_CR1 = (1UL << 13) | (1UL << 3) | (1UL << 2); /* UE | TE | RE */

    return ZE_SUCCESS;
}

void ZE_UART_Print(IN const char *p_str) {
    if (NULL == p_str) {
        return;
    }
    while ('\0' != *p_str) {
        if ('\n' == *p_str) {
           prv_uart_putc('\r');
        }
       prv_uart_putc(*p_str++);
    }
}

void ZE_UART_PrintHex32(IN uint32_t val) {
    static const char s_hex[] = "0123456789ABCDEF";
    for (int32_t shift = 28; shift >= 0; shift -= 4) {
       prv_uart_putc(s_hex[(val >> (uint32_t)shift) & 0x0FUL]);
    }
}