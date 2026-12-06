/********************************************************************************************************************************
 * @file main.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief Main entry point for STM32F103C8T6 bare-metal SysTick firmware.
 ********************************************************************************************************************************/

#include "Common/Base/All.h"
#include "Comm/STM-GPIO/GPIO.h"
#include "Comm/STM-UART/UART.h"
#include "App/ZE-Services/CAN-Classic/CAN.h"

#define STM_LED_PORT         ZE_GPIO_PORT_C
#define STM_LED_PIN          (13U)
#define STM_CAN_PERIOD_MS    (1000U)

int main(void) {
    uint32_t last_ms = 0U;

    (void)ZE_UART_Init(115200U);
    (void)ZE_GPIO_PinConfig(STM_LED_PORT, STM_LED_PIN, ZE_GPIO_MODE_OUTPUT_PP_2M);
    (void)ZE_GPIO_PinSet(STM_LED_PORT, STM_LED_PIN, true);

   ZE_UART_Print("\nZonalECU-FWv2 STM32F103C8T6 Booted (SysTick Bare-Metal)\n");
    (void)ZE_CAN_ServiceInit();

    last_ms = STM_TickGetMs();
    for (;;) {
        uint32_t now_ms = STM_TickGetMs();
        if ((now_ms - last_ms) >= STM_CAN_PERIOD_MS) {
            last_ms = now_ms;
            (void)ZE_GPIO_PinToggle(STM_LED_PORT, STM_LED_PIN);
           ZE_CAN_ServiceStep();
        }
    }
}