/********************************************************************************************************************************
 * @file Lights.c
 * @ingroup DIRECTORY
 * @brief Source file for [[Lights]]
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include "Lights.h"
#include "Comm/STM-Timer/Timer.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_LIGHTS_TURN_MASK      ((uint8_t)((1U << PIN_LEFT_TURN) | (1U << PIN_RIGHT_TURN)))
#define ZE_LIGHTS_STEADY_MASK    ((uint8_t)(ZE_LIGHTS_ALL_MASK & ~ZE_LIGHTS_TURN_MASK))

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

static const uint8_t s_light_pins[ZE_LIGHT_COUNT] = {
    PIN_LEFT_TURN,   PIN_LEFT_LOW_BEAM,   PIN_LEFT_HIGH_BEAM, PIN_FOG_LIGHT,
    PIN_BRAKE_LIGHT, PIN_RIGHT_HIGH_BEAM, PIN_RIGHT_LOW_BEAM, PIN_RIGHT_TURN,
};

static volatile uint8_t s_turn_mask = 0U;
static volatile bool s_turn_phase = false;

/* PUBLIC VARIABLES **************************************************************************************************************
 ********************************************************************************************************************************/

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

static bool prv_lights_is_turn(IN ze_light_id_t light_id) {
    return (ZE_LIGHT_LEFT_TURN == light_id) || (ZE_LIGHT_RIGHT_TURN == light_id);
}

static void prv_lights_blink_cb(void) {
    uint8_t mask = s_turn_mask;
    if (0U == mask) {
        return;
    }
    s_turn_phase = !s_turn_phase;
    GPIOA->BSRR = s_turn_phase ? (uint32_t)mask : ((uint32_t)mask << 16U);
}

static void prv_lights_apply_turn_mask(IN uint8_t turn_mask) {
    uint32_t primask = __get_PRIMASK();
    uint8_t next = (uint8_t)(turn_mask & ZE_LIGHTS_TURN_MASK);
    uint8_t off_bits = (uint8_t)(ZE_LIGHTS_TURN_MASK & ~next);

   __disable_irq();
    uint8_t prev = s_turn_mask;
    s_turn_mask = next;
    GPIOA->BSRR = (uint32_t)off_bits << 16U;

    if (0U == next) {
        s_turn_phase = false;
        (void)ZE_Timer_Stop(ZE_TIM_2);
    } else if (0U == prev) {
        s_turn_phase = true;
        GPIOA->BSRR = (uint32_t)next;
        (void)ZE_Timer_Start(ZE_TIM_2);
    } else if (s_turn_phase) {
        GPIOA->BSRR = (uint32_t)next;
    }
    if (0U == primask) {
       __enable_irq();
    }
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

ze_err_t ZE_Lights_Init(void) {
    uint32_t half_period_ms = 1000UL / (2UL * (uint32_t)ZE_LIGHT_FREQ_HZ);
    ze_err_t err;

    for (uint32_t idx = 0U; idx < ZE_LIGHT_COUNT; idx++) {
        err = ZE_GPIO_PinConfig(ZE_LIGHTS_PORT, s_light_pins[idx], ZE_GPIO_MODE_OUTPUT_PP_2M);
        if (ZE_SUCCESS != err) {
            return err;
        }
    }

    err = ZE_Timer_Init(ZE_TIM_2, (0UL == half_period_ms) ? 1UL : half_period_ms, prv_lights_blink_cb);
    if (ZE_SUCCESS != err) {
        return err;
    }

   ZE_Lights_SetMask(0U);
    return ZE_SUCCESS;
}

ze_err_t ZE_Lights_Set(IN ze_light_id_t light_id, IN bool on) {
    if (light_id >= ZE_LIGHT_COUNT) {
        return ZE_ERR_INVALID_ARG;
    }
    if (prv_lights_is_turn(light_id)) {
        uint8_t next_mask = on ? (uint8_t)(s_turn_mask | (1U << light_id)) : (uint8_t)(s_turn_mask & ~(1U << light_id));
       prv_lights_apply_turn_mask(next_mask);
        return ZE_SUCCESS;
    }
    return ZE_GPIO_PinSet(ZE_LIGHTS_PORT, s_light_pins[light_id], on);
}

ze_err_t ZE_Lights_Toggle(IN ze_light_id_t light_id) {
    if (light_id >= ZE_LIGHT_COUNT) {
        return ZE_ERR_INVALID_ARG;
    }
    if (prv_lights_is_turn(light_id)) {
       prv_lights_apply_turn_mask((uint8_t)(s_turn_mask ^ (1U << light_id)));
        return ZE_SUCCESS;
    }
    return ZE_GPIO_PinToggle(ZE_LIGHTS_PORT, s_light_pins[light_id]);
}

ze_err_t ZE_Lights_Get(IN ze_light_id_t light_id, OUT bool *p_on) {
    if ((light_id >= ZE_LIGHT_COUNT) || (NULL == p_on)) {
        return ZE_ERR_INVALID_ARG;
    }
    if (prv_lights_is_turn(light_id)) {
        *p_on = (0U != (s_turn_mask & (1U << light_id)));
    } else {
        *p_on = (0UL != (GPIOA->ODR & (1UL << s_light_pins[light_id])));
    }
    return ZE_SUCCESS;
}

void ZE_Lights_SetMask(IN uint8_t mask) {
    uint32_t set_bits = (uint32_t)(mask & ZE_LIGHTS_STEADY_MASK);
    uint32_t reset_bits = (uint32_t)((~mask) & ZE_LIGHTS_STEADY_MASK) << 16U;

   prv_lights_apply_turn_mask(mask);
    GPIOA->BSRR = set_bits | reset_bits;
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/