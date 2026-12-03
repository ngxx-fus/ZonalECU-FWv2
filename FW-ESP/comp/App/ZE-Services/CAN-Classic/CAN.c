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

#define ZE_CAN_TEST_CTX_PIN   (4)      /*!< CAN TX GPIO pin */
#define ZE_CAN_TEST_CRX_PIN   (5)      /*!< CAN RX GPIO pin */
#define ZE_CAN_TEST_STD_ID    (0x123U) /*!< Test CAN 2.0A 11-bit identifier */
#define ZE_CAN_TEST_HELLO_LEN (6U)     /*!< Payload length of "Hello!" */
#define ZE_CAN_TEST_PERIOD_MS (1000U)  /*!< Periodic send interval in milliseconds */

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

static ze_twai_instance_t s_can_ctrl = {0};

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

/** @brief   Send a single test CAN 2.0A frame containing "Hello!" via ESP-TWAI */
ze_err_t ZE_CAN_TestHello(void) {
    ze_err_t err = ZE_SUCCESS;
    const ze_twai_frame_t tx_msg = {
        .identifier = ZE_CAN_TEST_STD_ID,
        .id_format  = ZE_TWAI_ID_STD,
        .frame_type = ZE_TWAI_FRAME_DATA,
        .tx_mode    = ZE_TWAI_TX_NORMAL,
        .dlc        = ZE_CAN_TEST_HELLO_LEN,
        .data.u8 = {'H', 'e', 'l', 'l', 'o', '!'},
    };

    err = ZE_TWAI_Open(&s_can_ctrl, &s_can_conf);
    if ((ZE_SUCCESS != err) && (ZE_ERR_ALREADY_OPENED != err)) {
       ZE_LOGE("TWAI Open failed: %s (%d)", ZE_ErrToStr(err), err);
        return err;
    }

    err = ZE_TWAI_FrameSend(&s_can_ctrl, &tx_msg);
    if (ZE_SUCCESS != err) {
       ZE_LOGE("TWAI FrameSend \"Hello!\" failed: %s (%d)", ZE_ErrToStr(err), err);
        return err;
    }

   ZE_LOGI("TWAI sent CAN 2.0A ID=0x%03X data=\"Hello!\"", (unsigned)ZE_CAN_TEST_STD_ID);
    return ZE_SUCCESS;
}

/** @brief   FreeRTOS task entry for Classic CAN service (sends "Hello!" every 1s) */
void ZE_Thread_CAN(void *p_pv_parameters) {
    (void)p_pv_parameters;
    ze_twai_frame_t rx_msg = {0};

    for (;;) {
        (void)ZE_CAN_TestHello();

        while (ZE_SUCCESS == ZE_TWAI_FrameReceive(&s_can_ctrl, &rx_msg)) {
           ZE_LOGI("TWAI RX ID=0x%lX DLC=%u", (unsigned long)rx_msg.identifier, (unsigned)rx_msg.dlc);
        }

       ZE_RTOS_TaskSleep(ZE_CAN_TEST_PERIOD_MS);
    }
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/