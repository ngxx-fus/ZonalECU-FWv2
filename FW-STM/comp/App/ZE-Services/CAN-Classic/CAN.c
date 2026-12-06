/********************************************************************************************************************************
 * @file CAN.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief Classic CAN service implementation for STM32F103C8T6 (node ID ZE_CAN_ID = 0xEC1AU).
 ********************************************************************************************************************************/

#include "CAN.h"
#include "Comm/STM-CAN/CAN_Drv.h"
#include "Comm/STM-UART/UART.h"

#define ZE_CAN_MAX_RX_PER_STEP    (16U)

static uint32_t s_tx_counter = 0U;

ze_err_t ZE_CAN_ServiceInit(void) {
    ze_err_t err = ZE_CAN_Open();
    if (ZE_SUCCESS != err) {
       ZE_UART_Print("[ERR] bxCAN Open failed\n");
        return err;
    }
   ZE_UART_Print     ("[OK] bxCAN initialized @ 500 kbps (ID=0x");
   ZE_UART_PrintHex32(ZE_CAN_ID);
   ZE_UART_Print     (")\n");
    return ZE_SUCCESS;
}

void ZE_CAN_ServiceStep(void) {
    ze_can_frame_t tx_msg = {
        .identifier = ZE_CAN_ID,
        .id_format  = (ZE_CAN_ID > ZE_CAN_STD_ID_MASK) ? ZE_CAN_ID_EXT : ZE_CAN_ID_STD,
        .frame_type = ZE_CAN_FRAME_DATA,
        .dlc        = 4U,
    };
    ze_can_frame_t rx_msg = {0};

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

    for (uint32_t rx_idx = 0U; (rx_idx < ZE_CAN_MAX_RX_PER_STEP) && (ZE_SUCCESS == ZE_CAN_FrameReceive(&rx_msg)); rx_idx++) {
       ZE_UART_Print     ("[RX] ID=0x");
       ZE_UART_PrintHex32(rx_msg.identifier);
       ZE_UART_Print     (" DATA0=0x");
       ZE_UART_PrintHex32(rx_msg.data.u32[0]);
       ZE_UART_Print     ("\n");
    }
}