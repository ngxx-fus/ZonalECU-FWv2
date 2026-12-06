/********************************************************************************************************************************
 * @file GPIO.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief Bare-metal GPIO driver implementation for STM32F103C8T6.
 ********************************************************************************************************************************/

#include "GPIO.h"

#define REG32(addr)             (*(volatile uint32_t *)(addr))
#define RCC_APB2ENR             REG32(0x40021018UL)

#define GPIO_PORT_BASE(port)    (0x40010800UL + ((uint32_t)(port) * 0x400UL))
#define GPIO_CRL(port)          REG32(GPIO_PORT_BASE(port) + 0x00UL)
#define GPIO_CRH(port)          REG32(GPIO_PORT_BASE(port) + 0x04UL)
#define GPIO_IDR(port)          REG32(GPIO_PORT_BASE(port) + 0x08UL)
#define GPIO_ODR(port)          REG32(GPIO_PORT_BASE(port) + 0x0CUL)
#define GPIO_BSRR(port)         REG32(GPIO_PORT_BASE(port) + 0x10UL)

static bool prv_gpio_valid(ze_stm_gpio_port_t port, uint8_t pin) {
    return (port <= ZE_GPIO_PORT_C) && (pin < 16U);
}

ze_err_t ZE_GPIO_PinConfig(IN ze_stm_gpio_port_t port, IN uint8_t pin, IN ze_stm_gpio_mode_t mode) {
    if (!prv_gpio_valid(port, pin)) {
        return ZE_ERR_INVALID_ARG;
    }

    /* Enable IOPAEN (bit 2), IOPBEN (bit 3), or IOPCEN (bit 4) */
    RCC_APB2ENR |= (1UL << (2U + (uint32_t)port));

    if (pin < 8U) {
        uint32_t shift = (uint32_t)pin * 4U;
       GPIO_CRL(port) = (GPIO_CRL(port) & ~(0xFUL << shift)) | (((uint32_t)mode & 0xFUL) << shift);
    } else {
        uint32_t shift = ((uint32_t)pin - 8U) * 4U;
       GPIO_CRH(port) = (GPIO_CRH(port) & ~(0xFUL << shift)) | (((uint32_t)mode & 0xFUL) << shift);
    }
    return ZE_SUCCESS;
}

ze_err_t ZE_GPIO_PinSet(IN ze_stm_gpio_port_t port, IN uint8_t pin, IN bool high) {
    if (!prv_gpio_valid(port, pin)) {
        return ZE_ERR_INVALID_ARG;
    }
   GPIO_BSRR(port) = high ? (1UL << pin) : (1UL << (pin + 16U));
    return ZE_SUCCESS;
}

ze_err_t ZE_GPIO_PinToggle(IN ze_stm_gpio_port_t port, IN uint8_t pin) {
    if (!prv_gpio_valid(port, pin)) {
        return ZE_ERR_INVALID_ARG;
    }
   GPIO_ODR(port) ^= (1UL << pin);
    return ZE_SUCCESS;
}

ze_err_t ZE_GPIO_PinGet(IN ze_stm_gpio_port_t port, IN uint8_t pin, OUT bool *p_high) {
    if (!prv_gpio_valid(port, pin) || (NULL == p_high)) {
        return ZE_ERR_INVALID_ARG;
    }
    *p_high = (0UL != (GPIO_IDR(port) & (1UL << pin)));
    return ZE_SUCCESS;
}