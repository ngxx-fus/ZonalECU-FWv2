/********************************************************************************************************************************
 * @file CAN.c
 * @ingroup ZonalECU_FWv2
 * @brief Classic CAN service implementation and TWAI "Hello!" frame test
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include "CAN.h"

#include <stdint.h>

#include "App/ESP-FreeRTOS/All.h"
#include "Comm/ESP-Logger/SysLog.h"
#include "Comm/ESP-TWAI/TWAI.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_CAN_TEST_CTX_PIN        (27)        /*!< CAN TX GPIO pin */
#define ZE_CAN_TEST_CRX_PIN        (26)        /*!< CAN RX GPIO pin */
#define ZE_CAN_TEST_STD_ID         (ZE_CAN_ID) /*!< Test CAN 2.0A 11-bit identifier */
#define ZE_CAN_TEST_COUNTER_LEN    (4U)        /*!< Payload length of 32-bit test counter */
#define ZE_CAN_TEST_PERIOD_MS      (1000U)     /*!< Periodic send interval in milliseconds */

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

static ze_twai_instance_t s_can_ctrl = {0};
static uint32_t s_tx_counter = 0U;

static const ze_twai_conf_t s_can_conf = {
    .pin             = {.ctx = ZE_CAN_TEST_CTX_PIN,.crx = ZE_CAN_TEST_CRX_PIN,},
    .bit_rate        = ZE_TWAI_BITRATE_500K,
    .mode            = ZE_TWAI_MODE_NORMAL,
    .filter          = {.acc_code = 0U, .acc_mask = ZE_TWAI_FILTER_ACCEPT_ALL, .single_filter = true},
    .triple_sampling = false,
    .tx_timeout_ms   = 50U,
    .lock_timeout_us = 100000U,
};

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Send a single test CAN 2.0A frame containing a 32-bit counter (0..UINT32_MAX) via ESP-TWAI */
ze_err_t ZE_CAN_TestHello(void) {
    ze_err_t err = ZE_SUCCESS;
    ze_twai_info_t info = {0};
    ze_twai_frame_t tx_msg = {
        .identifier = ZE_CAN_TEST_STD_ID,
        .id_format  = (ZE_CAN_TEST_STD_ID > ZE_TWAI_STD_ID_MASK) ? ZE_TWAI_ID_EXT : ZE_TWAI_ID_STD,
        .frame_type = ZE_TWAI_FRAME_DATA,
        .tx_mode    = ZE_TWAI_TX_NORMAL,
        .dlc        = ZE_CAN_TEST_COUNTER_LEN,
    };

    tx_msg.data.u32[0] = s_tx_counter;

    err = ZE_TWAI_Open(&s_can_ctrl, &s_can_conf);
    if ((ZE_SUCCESS != err) && (ZE_ERR_ALREADY_OPENED != err)) {
       ZE_LOGE("TWAI Open failed: %s (%d)", ZE_ErrToStr(err), err);
        return err;
    }

    err = ZE_TWAI_FrameSend(&s_can_ctrl, &tx_msg);
    if (ZE_SUCCESS != err) {
        (void)ZE_TWAI_InfoRead(&s_can_ctrl, &info);
       ZE_LOGE("TWAI FrameSend cnt=%lu failed: %s (%d) [state=%d TEC=%lu REC=%lu]", (unsigned long)s_tx_counter,
               ZE_ErrToStr(err), err, (int)info.err_state, (unsigned long)info.tx_err_cnt, (unsigned long)info.rx_err_cnt);

        if (ZE_ERR_TIMEOUT == err) {
            (void)ZE_TWAI_TxAbort(&s_can_ctrl);
        } else if (ZE_ERR_CAN_BUS_OFF == err) {
            (void)ZE_TWAI_BusRecover(&s_can_ctrl);
        }
        return err;
    }

   ZE_LOGI("TWAI sent CAN 2.0A ID=0x%03X cnt=%lu", (unsigned)ZE_CAN_TEST_STD_ID, (unsigned long)s_tx_counter);
    s_tx_counter++;
    return ZE_SUCCESS;
}

/** @brief   FreeRTOS task entry for Classic CAN service (listens & ACKs bus frames without periodic TX spam) */
void ZE_Thread_CAN(void *p_pv_parameters) {
    (void)p_pv_parameters;
    ze_twai_frame_t rx_msg = {0};
    ze_twai_info_t info = {0};
    bool opened = false;

    for (;;) {
        if (!opened) {
            ze_err_t err = ZE_TWAI_Open(&s_can_ctrl, &s_can_conf);
            if ((ZE_SUCCESS == err) || (ZE_ERR_ALREADY_OPENED == err)) {
                opened = true;
            } else {
               ZE_LOGE          ("TWAI Open failed: %s (%d)", ZE_ErrToStr(err), err);
               ZE_RTOS_TaskSleep(ZE_CAN_TEST_PERIOD_MS);
                continue;
            }
        }

        if ((ZE_SUCCESS == ZE_TWAI_InfoRead(&s_can_ctrl, &info)) && (ZE_TWAI_ERR_BUS_OFF == info.err_state)) {
            (void)ZE_TWAI_BusRecover(&s_can_ctrl);
        }

        for (uint32_t rx_idx = 0U; (rx_idx < 16U) && (ZE_SUCCESS == ZE_TWAI_FrameReceive(&s_can_ctrl, &rx_msg)); rx_idx++) {
            static const char s_hex_lut[] = "0123456789ABCDEF";
            uint8_t dlc = (rx_msg.dlc <= ZE_TWAI_CLASSIC_MAX_DLC) ? rx_msg.dlc : ZE_TWAI_CLASSIC_MAX_DLC;
            char hex_buf[(3U * ZE_TWAI_CLASSIC_MAX_DLC) + 1U] = {0};
            char ascii_buf[ZE_TWAI_CLASSIC_MAX_DLC + 1U] = {0};
            uint32_t pos = 0U;

            for (uint8_t idx = 0U; idx < dlc; idx++) {
                uint8_t byte_val = rx_msg.data.u8[idx];
                if (0U < idx) {
                    hex_buf[pos++] = ' ';
                }
                hex_buf[pos++] = s_hex_lut[(byte_val >> 4U) & 0x0FU];
                hex_buf[pos++] = s_hex_lut[byte_val & 0x0FU];
                ascii_buf[idx] = ((byte_val >= 32U) && (byte_val < 127U)) ? (char)byte_val : '.';
            }

           ZE_LOGI("TWAI RX ID=0x%lX DLC=%u DATA=[%s] |%s|", (unsigned long)rx_msg.identifier, (unsigned)dlc, hex_buf,
                    ascii_buf);
        }

       ZE_RTOS_TaskSleep(100U);
    }
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/