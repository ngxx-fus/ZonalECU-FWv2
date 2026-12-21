/********************************************************************************************************************************
 * @file main.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief Main entry point for STM32F103C8T6 bare-metal SysTick firmware.
 ********************************************************************************************************************************/

#include "Common/Base/All.h"
#include "Comm/STM-GPIO/GPIO.h"
#include "Comm/STM-UART/UART.h"
#include "Comm/Lights/Lights.h"
#include "App/ZE-Services/CAN-Classic/CAN.h"

#define STM_LED_PORT         ZE_GPIO_PORT_C
#define STM_LED_PIN          (13U)
#define STM_CAN_PERIOD_MS    (1000U)
#define STM_IWDG_RELOAD      (1875U) /* ~3.0s timeout at 40 kHz LSI / 64 */

static void prv_iwdg_init(void) {
    IWDG->KR = 0x5555U; /* Enable register write access */
    IWDG->PR = 0x04U;   /* Prescaler /64 (~625 Hz) */
    IWDG->RLR = STM_IWDG_RELOAD;
    IWDG->KR = 0xAAAAU; /* Reload counter */
    IWDG->KR = 0xCCCCU; /* Start IWDG */
}

int main(void) {
    uint32_t last_ms = 0U;
    bool can_ready = false;
    #if (1U == ZE_LIGHT_BLINK_ALL_EN)
        bool blink_all_on = false;
        (void)can_ready;
    #endif

    (void)ZE_UART_Init(115200U);
    (void)ZE_GPIO_PinConfig(STM_LED_PORT, STM_LED_PIN, ZE_GPIO_MODE_OUTPUT_PP_2M);
    (void)ZE_GPIO_PinSet(STM_LED_PORT, STM_LED_PIN, true);
    (void)ZE_Lights_Init();

   ZE_UART_Print("\nZonalECU-FWv2 STM32F103C8T6 Booted (SysTick Bare-Metal)\n");
    can_ready = (ZE_SUCCESS == ZE_CAN_ServiceInit());
   prv_iwdg_init();

    last_ms = STM_TickGetMs();
    for (;;) {
        IWDG->KR = 0xAAAAU;

        #if (1U != ZE_LIGHT_BLINK_ALL_EN)
            if (can_ready) {
               ZE_CAN_ServiceStep();
            }
        #endif

        uint32_t now_ms = STM_TickGetMs();
        if ((now_ms - last_ms) >= STM_CAN_PERIOD_MS) {
            last_ms = now_ms;
            (void)ZE_GPIO_PinToggle(STM_LED_PORT, STM_LED_PIN);
            #if (1U == ZE_LIGHT_BLINK_ALL_EN)
                blink_all_on = !blink_all_on;
               ZE_Lights_SetMask(blink_all_on ? ZE_LIGHTS_ALL_MASK : 0U);
            #else
                if (!can_ready) {
                    can_ready = (ZE_SUCCESS == ZE_CAN_ServiceInit());
                }
            #endif
        }
    }
}