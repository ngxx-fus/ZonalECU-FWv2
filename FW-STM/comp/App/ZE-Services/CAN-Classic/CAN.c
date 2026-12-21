/********************************************************************************************************************************
 * @file CAN.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief Classic CAN service implementation for STM32F103C8T6 (node ID ZE_CAN_ID = 0xEC1AU).
 ********************************************************************************************************************************/

#include "CAN.h"
#include "Comm/Lights/Lights.h"
#include "Comm/STM-CAN/CAN_Drv.h"
#include "Comm/STM-UART/UART.h"
#include <string.h>

#define ZE_CAN_MAX_RX_PER_STEP    (16U)
#define ZE_CAN_TX_PERIOD_MS       (1000U)
#define ZE_CAN_HOLD_TIMEOUT_MS    (ZE_CAN_REACT_TIME_MS + ZE_CAN_REACT_TIME_DELTA_MS)

static uint32_t s_tx_counter = 0U;
static uint32_t s_last_tx_ms = 0U;
static uint32_t s_last_rx_ms = 0U;
static bool s_rx_active = false;

static bool prv_can_nibble_valid(IN uint32_t val) {
    return (ZE_LIGHT_ON == val) || (ZE_LIGHT_OFF == val);
}

static void prv_can_send_ack(void) {
    ze_can_frame_t ack_msg = {
        .identifier = ZE_CAN_ID,
        .id_format  = (ZE_CAN_ID > ZE_CAN_STD_ID_MASK) ? ZE_CAN_ID_EXT : ZE_CAN_ID_STD,
        .frame_type = ZE_CAN_FRAME_DATA,
        .dlc        = 2U,
    };

    ack_msg.data.u8[0] = 0xAAU;
    ack_msg.data.u8[1] = 0xAAU;
    (void)ZE_CAN_FrameSend(&ack_msg);
}

static void prv_can_apply_light_ctrl(IN uint32_t raw_word) {
    ze_can_light_ctrl_t ctrl;
    uint8_t mask = 0U;

    (void)memcpy(&ctrl, &raw_word, sizeof(ctrl));
    if (!prv_can_nibble_valid(ctrl.left_turn) || !prv_can_nibble_valid(ctrl.right_turn) || !prv_can_nibble_valid(ctrl.brake) ||
        !prv_can_nibble_valid(ctrl.fog) || !prv_can_nibble_valid(ctrl.high_beam) || !prv_can_nibble_valid(ctrl.low_beam)) {
        return;
    }

    if (ZE_LIGHT_ON == ctrl.left_turn) {
        mask |= (uint8_t)(1U << ZE_LIGHT_LEFT_TURN);
    }
    if (ZE_LIGHT_ON == ctrl.right_turn) {
        mask |= (uint8_t)(1U << ZE_LIGHT_RIGHT_TURN);
    }
    if (ZE_LIGHT_ON == ctrl.fog) {
        mask |= (uint8_t)(1U << ZE_LIGHT_FOG_LIGHT);
    }
    if (ZE_LIGHT_ON == ctrl.brake) {
        mask |= (uint8_t)(1U << ZE_LIGHT_BRAKE_LIGHT);
    }
    if (ZE_LIGHT_ON == ctrl.high_beam) {
        mask |= (uint8_t)((1U << ZE_LIGHT_LEFT_HIGH_BEAM) | (1U << ZE_LIGHT_RIGHT_HIGH_BEAM));
    }
    if (ZE_LIGHT_ON == ctrl.low_beam) {
        mask |= (uint8_t)((1U << ZE_LIGHT_LEFT_LOW_BEAM) | (1U << ZE_LIGHT_RIGHT_LOW_BEAM));
    }

   ZE_Lights_SetMask(mask);
    s_last_rx_ms = STM_TickGetMs();
    s_rx_active = true;
   prv_can_send_ack();
}

ze_err_t ZE_CAN_ServiceInit(void) {
    ze_err_t err = ZE_CAN_Open();
    if (ZE_SUCCESS != err) {
       ZE_UART_Print("[ERR] bxCAN Open failed\n");
        return err;
    }
    s_last_tx_ms = STM_TickGetMs();
    s_rx_active = false;
   ZE_Lights_SetMask (0U);
   ZE_UART_Print     ("[OK] bxCAN initialized @ 500 kbps (ID=0x");
   ZE_UART_PrintHex32(ZE_CAN_ID);
   ZE_UART_Print     (")\n");
    return ZE_SUCCESS;
}

void ZE_CAN_ServiceStep(void) {
    uint32_t now_ms = STM_TickGetMs();
    ze_can_frame_t rx_msg = {0};

    if ((now_ms - s_last_tx_ms) >= ZE_CAN_TX_PERIOD_MS) {
        ze_can_frame_t tx_msg = {
            .identifier = ZE_CAN_ID,
            .id_format  = (ZE_CAN_ID > ZE_CAN_STD_ID_MASK) ? ZE_CAN_ID_EXT : ZE_CAN_ID_STD,
            .frame_type = ZE_CAN_FRAME_DATA,
            .dlc        = 4U,
        };

        s_last_tx_ms = now_ms;
        tx_msg.data.u32[0] = s_tx_counter;
        if (ZE_SUCCESS == ZE_CAN_FrameSend(&tx_msg)) {
           ZE_UART_Print     ("[TX] ID=0x");
           ZE_UART_PrintHex32(tx_msg.identifier);
           ZE_UART_Print     (" CNT=0x");
           ZE_UART_PrintHex32(s_tx_counter);
           ZE_UART_Print     ("\n");
            s_tx_counter++;
        } else {
           ZE_UART_Print("[ERR] CAN TX timeout\n");
        }
    }

    for (uint32_t rx_idx = 0U; (rx_idx < ZE_CAN_MAX_RX_PER_STEP) && (ZE_SUCCESS == ZE_CAN_FrameReceive(&rx_msg)); rx_idx++) {
       ZE_UART_Print     ("[RX] ID=0x");
       ZE_UART_PrintHex32(rx_msg.identifier);
       ZE_UART_Print     (" DATA0=0x");
       ZE_UART_PrintHex32(rx_msg.data.u32[0]);
       ZE_UART_Print     ("\n");
        if ((ZE_CAN_FRAME_DATA == rx_msg.frame_type) && (rx_msg.dlc >= 4U)) {
           prv_can_apply_light_ctrl(rx_msg.data.u32[0]);
        }
    }

    if (s_rx_active && ((STM_TickGetMs() - s_last_rx_ms) >= ZE_CAN_HOLD_TIMEOUT_MS)) {
       ZE_Lights_SetMask(0U);
        s_rx_active = false;
    }
}