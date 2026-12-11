/********************************************************************************************************************************
 * @file Timer.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief Bare-metal periodic hardware timer implementation (TIM2/TIM3/TIM4) using CMSIS registers.
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include "Timer.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_TIM_TICK_HZ          (10000UL) /*!< 0.1 ms timer tick (supports 1..6553 ms in 16-bit ARR) */
#define ZE_TIM_MAX_PERIOD_MS    (6553UL)  /*!< Maximum single-stage period in milliseconds */

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

extern uint32_t g_stm_apb1_hz;

static TIM_TypeDef *const s_tim_regs[ZE_TIM_COUNT] = {TIM2, TIM3, TIM4};
static const uint32_t s_tim_rcc_bits[ZE_TIM_COUNT] = {RCC_APB1ENR_TIM2EN, RCC_APB1ENR_TIM3EN, RCC_APB1ENR_TIM4EN};
static const IRQn_Type s_tim_irqs[ZE_TIM_COUNT] = {TIM2_IRQn, TIM3_IRQn, TIM4_IRQn};
static volatile ze_tim_cb_t s_tim_cbs[ZE_TIM_COUNT] = {NULL, NULL, NULL};

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

static void prv_tim_irq_dispatch(ze_tim_id_t tim_id) {
    TIM_TypeDef *p_tim = s_tim_regs[tim_id];

    if (0UL != (p_tim->SR & TIM_SR_UIF)) {
        p_tim->SR &= ~TIM_SR_UIF;
        if (NULL != s_tim_cbs[tim_id]) {
            s_tim_cbs[tim_id]();
        }
    }
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

void TIM2_IRQHandler(void) {
   prv_tim_irq_dispatch(ZE_TIM_2);
}

void TIM3_IRQHandler(void) {
   prv_tim_irq_dispatch(ZE_TIM_3);
}

void TIM4_IRQHandler(void) {
   prv_tim_irq_dispatch(ZE_TIM_4);
}

ze_err_t ZE_Timer_Init(IN ze_tim_id_t tim_id, IN uint32_t period_ms, IN ze_tim_cb_t cb) {
    TIM_TypeDef *p_tim;
    uint32_t tim_clk_hz;
    uint32_t psc;
    uint32_t arr;

    if ((tim_id >= ZE_TIM_COUNT) || (0UL == period_ms) || (period_ms > ZE_TIM_MAX_PERIOD_MS)) {
        return ZE_ERR_INVALID_ARG;
    }

    p_tim = s_tim_regs[tim_id];
    s_tim_cbs[tim_id] = cb;

    /* Enable TIMx clock on APB1 */
    RCC->APB1ENR |= s_tim_rcc_bits[tim_id];

    /* On STM32F103, APB1 prescaler != 1 doubles the timer clock (36 MHz -> 72 MHz) */
    tim_clk_hz = (8000000UL == g_stm_apb1_hz) ? 8000000UL : (g_stm_apb1_hz * 2UL);
    psc = (tim_clk_hz / ZE_TIM_TICK_HZ) - 1UL;
    arr = (period_ms * (ZE_TIM_TICK_HZ / 1000UL)) - 1UL;

    p_tim->CR1 &= ~TIM_CR1_CEN;
    p_tim->PSC = (uint16_t)psc;
    p_tim->ARR = (uint16_t)arr;
    p_tim->EGR = TIM_EGR_UG;
    p_tim->SR = 0U;
    p_tim->DIER |= TIM_DIER_UIE;

   NVIC_EnableIRQ(s_tim_irqs[tim_id]);
    return ZE_SUCCESS;
}

ze_err_t ZE_Timer_Start(IN ze_tim_id_t tim_id) {
    if (tim_id >= ZE_TIM_COUNT) {
        return ZE_ERR_INVALID_ARG;
    }
    s_tim_regs[tim_id]->CNT = 0U;
    s_tim_regs[tim_id]->CR1 |= TIM_CR1_CEN;
    return ZE_SUCCESS;
}

ze_err_t ZE_Timer_Stop(IN ze_tim_id_t tim_id) {
    if (tim_id >= ZE_TIM_COUNT) {
        return ZE_ERR_INVALID_ARG;
    }
    s_tim_regs[tim_id]->CR1 &= ~TIM_CR1_CEN;
    return ZE_SUCCESS;
}