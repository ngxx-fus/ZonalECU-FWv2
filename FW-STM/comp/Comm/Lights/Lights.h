/********************************************************************************************************************************
 * @file Lights.h
 * @ingroup ZonalECU_FWv2
 * @brief Header file for [[Lights]]
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __LIGHTS_H__
#define __LIGHTS_H__

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include "Common/Base/All.h"
#include "Common/Error/All.h"
#include "Comm/STM-GPIO/GPIO.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_HEADER

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_LIGHTS_PORT           ZE_GPIO_PORT_A /*!< GPIO port hosting PA0..PA7 */
#define PIN_LEFT_TURN            (0U)           /*!< PA0: Left turn signal */
#define PIN_LEFT_LOW_BEAM        (1U)           /*!< PA1: Left low beam */
#define PIN_LEFT_HIGH_BEAM       (2U)           /*!< PA2: Left high beam */
#define PIN_FOG_LIGHT            (3U)           /*!< PA3: Fog light */
#define PIN_BRAKE_LIGHT          (4U)           /*!< PA4: Brake light */
#define PIN_RIGHT_HIGH_BEAM      (5U)           /*!< PA5: Right high beam */
#define PIN_RIGHT_LOW_BEAM       (6U)           /*!< PA6: Right low beam */
#define PIN_RIGHT_TURN           (7U)           /*!< PA7: Right turn signal */
#define ZE_LIGHTS_ALL_MASK       (0xFFU)        /*!< Bitmask covering PA0..PA7 */

#define ZE_LIGHT_FREQ_HZ         (5U)
#define ZE_LIGHT_BLINK_ALL_EN    (0U)           /*!< 1U: Blink all 8 LEDs (PA0..PA7) in main loop for hardware test */

#define ZE_LIGHT_ON              (0xA)
#define ZE_LIGHT_OFF             (0x5)

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief Exterior light channel identifiers */
typedef enum ze_light_id_e {
    ZE_LIGHT_LEFT_TURN       = 0U, /*!< PA0: Left turn signal */
    ZE_LIGHT_LEFT_LOW_BEAM   = 1U, /*!< PA1: Left low beam */
    ZE_LIGHT_LEFT_HIGH_BEAM  = 2U, /*!< PA2: Left high beam */
    ZE_LIGHT_FOG_LIGHT       = 3U, /*!< PA3: Fog light */
    ZE_LIGHT_BRAKE_LIGHT     = 4U, /*!< PA4: Brake light */
    ZE_LIGHT_RIGHT_HIGH_BEAM = 5U, /*!< PA5: Right high beam */
    ZE_LIGHT_RIGHT_LOW_BEAM  = 6U, /*!< PA6: Right low beam */
    ZE_LIGHT_RIGHT_TURN      = 7U, /*!< PA7: Right turn signal */
    ZE_LIGHT_COUNT           = 8U, /*!< Total number of light channels */
} ze_light_id_t;

typedef struct ze_can_light_ctrl_st {
    uint32_t left_turn : 4;
    uint32_t right_turn : 4;
    uint32_t brake : 4;
    uint32_t fog : 4;
    uint32_t high_beam : 4;
    uint32_t low_beam : 4;
    uint32_t crc8 : 8;
} ze_can_light_ctrl_t;

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED VARIABLES **************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief Initialize PA0..PA5 as push-pull outputs and turn all lights off. */
ze_err_t ZE_Lights_Init(void);

/** @brief Turn a specific light channel on or off. */
ze_err_t ZE_Lights_Set(IN ze_light_id_t light_id, IN bool state);

/** @brief Toggle a specific light channel. */
ze_err_t ZE_Lights_Toggle(IN ze_light_id_t light_id); // except: left/right-turn

/** @brief Read current output state of a specific light channel. */
ze_err_t ZE_Lights_Get(IN ze_light_id_t light_id, OUT bool *p_on);

/** @brief Atomically update all 6 light channels (bits 0..5) via GPIOA->BSRR. */
void ZE_Lights_SetMask(IN uint8_t mask);

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_FOOTER

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __LIGHTS_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/