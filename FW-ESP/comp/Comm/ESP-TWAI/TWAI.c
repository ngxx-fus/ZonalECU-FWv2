/********************************************************************************************************************************
 * @file TWAI.c
 * @ingroup ZonalECU_FWv2
 * @brief Bare-metal TWAI (CAN 2.0A / 2.0B) driver implementation over ESP-IDF LL (twai_ll)
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_private/periph_ctrl.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "hal/gpio_ll.h"
#include "hal/twai_ll.h"
#include "hal/twai_periph.h"
#include "soc/gpio_periph.h"

#include "TWAI.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_TWAI_MAGIC_OPEN          CHART2UINT32('T', 'W', 'A', 'I') /*!< Magic key marking an open TWAI instance */
#define ZE_TWAI_CONTROLLER_ID       (0)                              /*!< Primary TWAI controller index */
#define ZE_TWAI_ERR_WARN_DEFAULT    (96U)                            /*!< Default Error Warning Limit (EWL) */
#define ZE_TWAI_POLL_STEP_US        (10U)                            /*!< Polling step delay in microseconds */
#define ZE_TWAI_US_PER_MS           (1000U)                          /*!< Microseconds per millisecond */

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief Precomputed bus timing parameters for 80 MHz APB clock */
typedef struct ze_twai_timing_entry_st {
    ze_twai_bitrate_t bitrate; /*!< Target bus bitrate in bps */
    uint32_t          brp;     /*!< Baud rate prescaler */
    uint32_t          tseg1;   /*!< Time segment 1 */
    uint32_t          tseg2;   /*!< Time segment 2 */
    uint32_t          sjw;     /*!< Synchronization jump width */
} ze_twai_timing_entry_t;

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief Lookup table for standard CAN bitrates at 80 MHz APB clock */
static const ze_twai_timing_entry_t s_twai_timing_table[] = {
    {.bitrate = ZE_TWAI_BITRATE_25K, .brp = 128U, .tseg1 = 16U, .tseg2 = 8U, .sjw = 3U},
    {.bitrate = ZE_TWAI_BITRATE_50K, .brp = 80U, .tseg1 = 15U, .tseg2 = 4U, .sjw = 3U},
    {.bitrate = ZE_TWAI_BITRATE_100K, .brp = 40U, .tseg1 = 15U, .tseg2 = 4U, .sjw = 3U},
    {.bitrate = ZE_TWAI_BITRATE_125K, .brp = 32U, .tseg1 = 15U, .tseg2 = 4U, .sjw = 3U},
    {.bitrate = ZE_TWAI_BITRATE_250K, .brp = 16U, .tseg1 = 15U, .tseg2 = 4U, .sjw = 3U},
    {.bitrate = ZE_TWAI_BITRATE_500K, .brp = 8U, .tseg1 = 15U, .tseg2 = 4U, .sjw = 3U},
    {.bitrate = ZE_TWAI_BITRATE_800K, .brp = 4U, .tseg1 = 16U, .tseg2 = 8U, .sjw = 3U},
    {.bitrate = ZE_TWAI_BITRATE_1000K, .brp = 4U, .tseg1 = 15U, .tseg2 = 4U, .sjw = 3U},
};

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Validate that a TWAI instance is non-NULL, open, and bound to hardware */
static inline bool prv_twai_is_open(ro ze_twai_instance_t ro_ptr p_ctrl) {
    if (IS_NULL(p_ctrl) || (ZE_TWAI_MAGIC_OPEN != p_ctrl->open) || IS_NULL(p_ctrl->p_conf) || IS_NULL(p_ctrl->p_hw)) {
        return false;
    }

    return true;
}

/** @brief   Acquire the per-instance C11 atomic spinlock (RTOS-independent) */
static inline ze_err_t prv_twai_lock(inout ze_twai_instance_t rw_ptr p_ctrl) {
    uint32_t lock_us = (0U == p_ctrl->p_conf->lock_timeout_us) ? ZE_TWAI_DEFAULT_LOCK_US : p_ctrl->p_conf->lock_timeout_us;

    for (uint32_t elapsed = 0U; elapsed < lock_us; ++elapsed) {
        if (!atomic_exchange_explicit(&p_ctrl->lock, true, memory_order_acquire)) {
            return ZE_SUCCESS;
        }
       esp_rom_delay_us(1U);
    }

    return ZE_ERR_TIMEOUT;
}

/** @brief   Release the per-instance C11 atomic spinlock */
static inline void prv_twai_unlock(inout ze_twai_instance_t rw_ptr p_ctrl) {
   atomic_store_explicit(&p_ctrl->lock, false, memory_order_release);
}

/** @brief   Look up bus timing parameters for a standard bitrate */
static bool prv_twai_find_timing(in ze_twai_bitrate_t bitrate, out ze_twai_timing_entry_t rw_ptr p_timing) {
    const uint32_t count = (uint32_t)(sizeof(s_twai_timing_table) / sizeof(s_twai_timing_table[0]));

    for (uint32_t idx = 0U; idx < count; ++idx) {
        if (s_twai_timing_table[idx].bitrate == bitrate) {
            *p_timing = s_twai_timing_table[idx];
            return true;
        }
    }

    return false;
}

/** @brief   Configure TX and RX GPIO pins via bare-metal GPIO matrix */
static ze_err_t prv_twai_config_pins(ro ze_twai_conf_t ro_ptr p_conf) {
    if ((p_conf->pin.ctx < 0) || (p_conf->pin.crx < 0) || ((uint32_t)p_conf->pin.ctx >= GPIO_PIN_COUNT) ||
        ((uint32_t)p_conf->pin.crx >= GPIO_PIN_COUNT)) {
        return ZE_ERR_INVALID_ARG;
    }

    /* Configure CTX (TX output) */
   esp_rom_gpio_pad_select_gpio   ((uint32_t)p_conf->pin.ctx);
   gpio_ll_output_enable          (&GPIO, (uint32_t)p_conf->pin.ctx);
   esp_rom_gpio_connect_out_signal((uint32_t)p_conf->pin.ctx, twai_periph_signals[ZE_TWAI_CONTROLLER_ID].tx_sig, false, false);

    /* Configure CRX (RX input) */
   esp_rom_gpio_pad_select_gpio  ((uint32_t)p_conf->pin.crx);
   gpio_ll_input_enable          (&GPIO, (uint32_t)p_conf->pin.crx);
   esp_rom_gpio_connect_in_signal((uint32_t)p_conf->pin.crx, twai_periph_signals[ZE_TWAI_CONTROLLER_ID].rx_sig, false);

    return ZE_SUCCESS;
}

/** @brief   Apply timing, acceptance filter, and operating mode while TWAI is in reset mode */
static ze_err_t prv_twai_apply_config(inout twai_dev_t rw_ptr p_hw, ro ze_twai_conf_t ro_ptr p_conf) {
    ze_twai_timing_entry_t timing = {0};
    uint32_t acc_code = 0U;
    uint32_t acc_mask = ZE_TWAI_FILTER_ACCEPT_ALL;
    bool s_filter = true;
    bool listen = false;
    bool no_ack = false;
    bool loopback = false;

    if (!prv_twai_find_timing(p_conf->bit_rate, &timing)) {
        return ZE_ERR_INVALID_ARG;
    }

    if (0U != p_conf->filter.acc_mask) {
        acc_code = p_conf->filter.acc_code;
        acc_mask = p_conf->filter.acc_mask;
        s_filter = p_conf->filter.single_filter;
    }

    switch (p_conf->mode) {
        case ZE_TWAI_MODE_NORMAL:
            break;
        case ZE_TWAI_MODE_NO_ACK:
            no_ack = true;
            break;
        case ZE_TWAI_MODE_LISTEN_ONLY:
            listen = true;
            break;
        case ZE_TWAI_MODE_LOOPBACK:
            loopback = true;
            no_ack = true;
            break;
        default:
            return ZE_ERR_INVALID_ARG;
    }

   twai_ll_enter_reset_mode(p_hw);
    #if CONFIG_IDF_TARGET_ESP32
       twai_ll_enable_extended_reg_layout(p_hw);
    #endif
   twai_ll_set_bus_timing   (p_hw, timing.brp, timing.sjw, timing.tseg1, timing.tseg2, p_conf->triple_sampling);
   twai_ll_set_acc_filter   (p_hw, acc_code, acc_mask, s_filter);
   twai_ll_set_err_warn_lim (p_hw, ZE_TWAI_ERR_WARN_DEFAULT);
   twai_ll_set_tec          (p_hw, 0U);
   twai_ll_set_rec          (p_hw, 0U);
   twai_ll_set_mode         (p_hw, listen, no_ack, loopback);
   twai_ll_set_enabled_intrs(p_hw, TWAI_LL_DRIVER_INTERRUPTS);
    (void)twai_ll_get_and_clear_intrs(p_hw);
   twai_ll_exit_reset_mode(p_hw);

    return ZE_SUCCESS;
}

/** @brief   Encode ze_twai_frame_t into hardware twai_ll_frame_buffer_t layout */
static void prv_twai_encode_frame(ro ze_twai_frame_t ro_ptr p_frame, out twai_ll_frame_buffer_t rw_ptr p_hw_frame) {
    bool is_ext = (ZE_TWAI_ID_EXT == p_frame->id_format);
    bool is_rtr = (ZE_TWAI_FRAME_REMOTE == p_frame->frame_type);

    (void)memset(p_hw_frame, 0, sizeof(*p_hw_frame));
    p_hw_frame->dlc = p_frame->dlc & 0x0FU;
    p_hw_frame->frame_format = is_ext ? 1U : 0U;
    p_hw_frame->rtr = is_rtr ? 1U : 0U;
    p_hw_frame->self_reception = ((ZE_TWAI_TX_SELF_RX == p_frame->tx_mode) || (ZE_TWAI_TX_SELF_SINGLE_SHOT == p_frame->tx_mode))
                                     ? 1U
                                     : 0U;
    p_hw_frame->single_shot = ((ZE_TWAI_TX_SINGLE_SHOT == p_frame->tx_mode) || (ZE_TWAI_TX_SELF_SINGLE_SHOT == p_frame->tx_mode))
                                  ? 1U
                                  : 0U;

    if (is_ext) {
        uint32_t id_shifted = (p_frame->identifier & ZE_TWAI_EXT_ID_MASK) << 3U;
        p_hw_frame->extended.id[0] = (uint8_t)((id_shifted >> 24U) & 0xFFU);
        p_hw_frame->extended.id[1] = (uint8_t)((id_shifted >> 16U) & 0xFFU);
        p_hw_frame->extended.id[2] = (uint8_t)((id_shifted >> 8U) & 0xFFU);
        p_hw_frame->extended.id[3] = (uint8_t)(id_shifted & 0xFFU);
    } else {
        uint16_t id_shifted = (uint16_t)((p_frame->identifier & ZE_TWAI_STD_ID_MASK) << 5U);
        p_hw_frame->standard.id[0] = (uint8_t)((id_shifted >> 8U) & 0xFFU);
        p_hw_frame->standard.id[1] = (uint8_t)(id_shifted & 0xFFU);
    }

    if (!is_rtr) {
        uint8_t *p_dst = is_ext ? p_hw_frame->extended.data : p_hw_frame->standard.data;
        for (uint8_t idx = 0U; (idx < p_frame->dlc) && (idx < ZE_TWAI_CLASSIC_MAX_DLC); ++idx) {
            p_dst[idx] = p_frame->data.u8[idx];
        }
    }
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Initialize TWAI hardware, GPIO matrix (CTX/CRX), bus timing, filter, and mode */
ze_err_t ZE_TWAI_Open(inout ze_twai_instance_t rw_ptr p_ctrl, ro ze_twai_conf_t ro_ptr p_conf) {
    ze_err_t err = ZE_SUCCESS;
    twai_dev_t *p_hw = TWAI_LL_GET_HW(ZE_TWAI_CONTROLLER_ID);

    if (IS_NULL(p_ctrl) || IS_NULL(p_conf) || IS_NULL(p_hw)) {
        return ZE_ERR_INVALID_ARG;
    }

    if (ZE_TWAI_MAGIC_OPEN == p_ctrl->open) {
        return ZE_ERR_ALREADY_OPENED;
    }

    err = prv_twai_config_pins(p_conf);
    if (ZE_SUCCESS != err) {
        return err;
    }

   PERIPH_RCC_ATOMIC() {
       twai_ll_enable_bus_clock(ZE_TWAI_CONTROLLER_ID, true);
       twai_ll_reset_register  (ZE_TWAI_CONTROLLER_ID);
       twai_ll_enable_clock    (ZE_TWAI_CONTROLLER_ID, true);
    }

    err = prv_twai_apply_config(p_hw, p_conf);
    if (ZE_SUCCESS != err) {
       PERIPH_RCC_ATOMIC() {
           twai_ll_enable_clock    (ZE_TWAI_CONTROLLER_ID, false);
           twai_ll_enable_bus_clock(ZE_TWAI_CONTROLLER_ID, false);
        }
        return err;
    }

   atomic_store_explicit(&p_ctrl->lock, false, memory_order_release);
    p_ctrl->p_conf = p_conf;
    p_ctrl->p_hw = p_hw;
    p_ctrl->p_callback = NULL;
    p_ctrl->p_context = NULL;
    p_ctrl->open = ZE_TWAI_MAGIC_OPEN;

    return ZE_SUCCESS;
}

/** @brief   Reconfigure TWAI bus timing, filter, and mode safely via hardware reset mode */
ze_err_t ZE_TWAI_Reconfig(inout ze_twai_instance_t rw_ptr p_ctrl, ro ze_twai_conf_t ro_ptr p_conf) {
    ze_err_t err = ZE_SUCCESS;

    if (!prv_twai_is_open(p_ctrl) || IS_NULL(p_conf)) {
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_twai_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        return err;
    }

    err = prv_twai_config_pins(p_conf);
    if (ZE_SUCCESS == err) {
        err = prv_twai_apply_config(p_ctrl->p_hw, p_conf);
    }
    if (ZE_SUCCESS == err) {
        p_ctrl->p_conf = p_conf;
    }

   prv_twai_unlock(p_ctrl);
    return err;
}

/** @brief   Read live TWAI status, error state, TEC/REC counters, and RX FIFO count */
ze_err_t ZE_TWAI_InfoRead(inout ze_twai_instance_t rw_ptr p_ctrl, out ze_twai_info_t rw_ptr p_info) {
    uint32_t hw_stat = 0U;
    uint32_t tec = 0U;
    uint32_t rec = 0U;
    uint32_t ewl = 0U;
    ze_err_t err = ZE_SUCCESS;

    if (!prv_twai_is_open(p_ctrl) || IS_NULL(p_info)) {
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_twai_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        return err;
    }

    hw_stat = twai_ll_get_status(p_ctrl->p_hw);
    tec = twai_ll_get_tec(p_ctrl->p_hw);
    rec = twai_ll_get_rec(p_ctrl->p_hw);
    ewl = twai_ll_get_err_warn_lim(p_ctrl->p_hw);

    p_info->bit_rate = p_ctrl->p_conf->bit_rate;
    p_info->mode = p_ctrl->p_conf->mode;
    p_info->tx_err_cnt = tec;
    p_info->rx_err_cnt = rec;
    p_info->rx_msg_count = twai_ll_get_rx_msg_count(p_ctrl->p_hw);
    p_info->hw_status = hw_stat;
    p_info->is_bus_off = (0U != (hw_stat & TWAI_LL_STATUS_BS));
    p_info->is_rx_overrun = (0U != (hw_stat & TWAI_LL_STATUS_DOS));

    if (p_info->is_bus_off) {
        p_info->err_state = ZE_TWAI_ERR_BUS_OFF;
    } else if ((tec >= 128U) || (rec >= 128U)) {
        p_info->err_state = ZE_TWAI_ERR_PASSIVE;
    } else if ((tec >= ewl) || (rec >= ewl)) {
        p_info->err_state = ZE_TWAI_ERR_WARNING;
    } else {
        p_info->err_state = ZE_TWAI_ERR_ACTIVE;
    }

   prv_twai_unlock(p_ctrl);
    return ZE_SUCCESS;
}

/** @brief   Transmit a Classic CAN 2.0A or 2.0B frame (polling TX buffer & completion) */
ze_err_t ZE_TWAI_FrameSend(inout ze_twai_instance_t rw_ptr p_ctrl, ro ze_twai_frame_t ro_ptr p_tx_frame) {
    twai_ll_frame_buffer_t hw_frame = {0};
    uint32_t timeout_us = 0U;
    uint32_t elapsed_us = 0U;
    uint32_t status = 0U;
    ze_err_t err = ZE_SUCCESS;

    if (!prv_twai_is_open(p_ctrl) || IS_NULL(p_tx_frame)) {
        return ZE_ERR_INVALID_ARG;
    }

    if (p_tx_frame->dlc > ZE_TWAI_CLASSIC_MAX_DLC) {
        return ZE_ERR_CAN_INVALID_DLC;
    }

    if (((ZE_TWAI_ID_STD == p_tx_frame->id_format) && (p_tx_frame->identifier > ZE_TWAI_STD_ID_MASK)) ||
        ((ZE_TWAI_ID_EXT == p_tx_frame->id_format) && (p_tx_frame->identifier > ZE_TWAI_EXT_ID_MASK))) {
        return ZE_ERR_CAN_INVALID_ID;
    }

    timeout_us = ((0U == p_ctrl->p_conf->tx_timeout_ms) ? ZE_TWAI_DEFAULT_TIMEOUT_MS : p_ctrl->p_conf->tx_timeout_ms) *
                 ZE_TWAI_US_PER_MS;

    err = prv_twai_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        return err;
    }

    status = twai_ll_get_status(p_ctrl->p_hw);
    if (0U != (status & TWAI_LL_STATUS_BS)) {
       prv_twai_unlock(p_ctrl);
        return ZE_ERR_CAN_BUS_OFF;
    }

    while (0U == (twai_ll_get_status(p_ctrl->p_hw) & TWAI_LL_STATUS_TBS)) {
        if (elapsed_us >= timeout_us) {
           prv_twai_unlock(p_ctrl);
            return ZE_ERR_TIMEOUT;
        }
       esp_rom_delay_us(ZE_TWAI_POLL_STEP_US);
        elapsed_us += ZE_TWAI_POLL_STEP_US;
    }

   prv_twai_encode_frame(p_tx_frame, &hw_frame);
   twai_ll_set_tx_buffer(p_ctrl->p_hw, &hw_frame);

    switch (p_tx_frame->tx_mode) {
        case ZE_TWAI_TX_SINGLE_SHOT:
           twai_ll_set_cmd_tx_single_shot(p_ctrl->p_hw);
            break;
        case ZE_TWAI_TX_SELF_RX:
           twai_ll_set_cmd_self_rx_request(p_ctrl->p_hw);
            break;
        case ZE_TWAI_TX_SELF_SINGLE_SHOT:
           twai_ll_set_cmd_self_rx_single_shot(p_ctrl->p_hw);
            break;
        default:
           twai_ll_set_cmd_tx(p_ctrl->p_hw);
            break;
    }

    while (0U == (twai_ll_get_status(p_ctrl->p_hw) & TWAI_LL_STATUS_TCS)) {
        if (0U != (twai_ll_get_status(p_ctrl->p_hw) & TWAI_LL_STATUS_BS)) {
           prv_twai_unlock(p_ctrl);
            return ZE_ERR_CAN_BUS_OFF;
        }
        if (elapsed_us >= timeout_us) {
           prv_twai_unlock(p_ctrl);
            return ZE_ERR_TIMEOUT;
        }
       esp_rom_delay_us(ZE_TWAI_POLL_STEP_US);
        elapsed_us += ZE_TWAI_POLL_STEP_US;
    }

   prv_twai_unlock(p_ctrl);
    return ZE_SUCCESS;
}

/** @brief   Receive one Classic CAN 2.0A or 2.0B frame from hardware RX FIFO (non-blocking) */
ze_err_t ZE_TWAI_FrameReceive(inout ze_twai_instance_t rw_ptr p_ctrl, out ze_twai_frame_t rw_ptr p_rx_frame) {
    twai_ll_frame_buffer_t hw_frame = {0};
    twai_frame_header_t header = {0};
    ze_err_t err = ZE_SUCCESS;

    if (!prv_twai_is_open(p_ctrl) || IS_NULL(p_rx_frame)) {
        return ZE_ERR_INVALID_ARG;
    }

    (void)memset(p_rx_frame, 0, sizeof(*p_rx_frame));

    err = prv_twai_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        return err;
    }

    if (0U == (twai_ll_get_status(p_ctrl->p_hw) & TWAI_LL_STATUS_RBS)) {
       prv_twai_unlock(p_ctrl);
        return ZE_ERR_CAN_RX_EMPTY;
    }

   twai_ll_get_rx_buffer            (p_ctrl->p_hw, &hw_frame);
   twai_ll_set_cmd_release_rx_buffer(p_ctrl->p_hw);

   twai_ll_parse_frame_header(&hw_frame, &header);
    p_rx_frame->identifier = header.id;
    p_rx_frame->id_format = (0U != header.ide) ? ZE_TWAI_ID_EXT : ZE_TWAI_ID_STD;
    p_rx_frame->frame_type = (0U != header.rtr) ? ZE_TWAI_FRAME_REMOTE : ZE_TWAI_FRAME_DATA;
    p_rx_frame->dlc = (header.dlc > ZE_TWAI_CLASSIC_MAX_DLC) ? ZE_TWAI_CLASSIC_MAX_DLC : (uint8_t)header.dlc;

   twai_ll_parse_frame_data(&hw_frame, p_rx_frame->data.u8, ZE_TWAI_CLASSIC_MAX_DLC);

   prv_twai_unlock(p_ctrl);
    return ZE_SUCCESS;
}

/** @brief   Register an optional user callback and context for TWAI notifications */
ze_err_t ZE_TWAI_CallBackSet(inout ze_twai_instance_t rw_ptr p_ctrl,                                                             \
                             in    ze_twai_callback_t        p_callback,                                                         \
                             rw    void               rw_ptr p_context) {
    if (!prv_twai_is_open(p_ctrl)) {
        return ZE_ERR_INVALID_ARG;
    }

    p_ctrl->p_callback = p_callback;
    p_ctrl->p_context = p_context;

    return ZE_SUCCESS;
}

/** @brief   Update hardware acceptance filter while temporarily entering reset mode */
ze_err_t ZE_TWAI_FilterSet(inout ze_twai_instance_t rw_ptr p_ctrl, ro ze_twai_filter_t ro_ptr p_filter) {
    uint32_t acc_mask = ZE_TWAI_FILTER_ACCEPT_ALL;
    ze_err_t err = ZE_SUCCESS;

    if (!prv_twai_is_open(p_ctrl) || IS_NULL(p_filter)) {
        return ZE_ERR_INVALID_ARG;
    }

    if (0U != p_filter->acc_mask) {
        acc_mask = p_filter->acc_mask;
    }

    err = prv_twai_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        return err;
    }

   twai_ll_enter_reset_mode(p_ctrl->p_hw);
   twai_ll_set_acc_filter  (p_ctrl->p_hw, p_filter->acc_code, acc_mask, p_filter->single_filter);
   twai_ll_exit_reset_mode (p_ctrl->p_hw);

   prv_twai_unlock(p_ctrl);
    return ZE_SUCCESS;
}

/** @brief   Initiate Bus-Off recovery by resetting TEC/REC and exiting reset mode */
ze_err_t ZE_TWAI_BusRecover(inout ze_twai_instance_t rw_ptr p_ctrl) {
    ze_err_t err = ZE_SUCCESS;

    if (!prv_twai_is_open(p_ctrl)) {
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_twai_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        return err;
    }

   twai_ll_enter_reset_mode(p_ctrl->p_hw);
   twai_ll_set_tec         (p_ctrl->p_hw, 0U);
   twai_ll_set_rec         (p_ctrl->p_hw, 0U);
   twai_ll_exit_reset_mode (p_ctrl->p_hw);

   prv_twai_unlock(p_ctrl);
    return ZE_SUCCESS;
}

/** @brief   Drain all pending frames in RX FIFO and clear Data Overrun status */
ze_err_t ZE_TWAI_RxClear(inout ze_twai_instance_t rw_ptr p_ctrl) {
    ze_err_t err = ZE_SUCCESS;

    if (!prv_twai_is_open(p_ctrl)) {
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_twai_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        return err;
    }

    while (0U != (twai_ll_get_status(p_ctrl->p_hw) & TWAI_LL_STATUS_RBS)) {
       twai_ll_set_cmd_release_rx_buffer(p_ctrl->p_hw);
    }
   twai_ll_set_cmd_clear_data_overrun(p_ctrl->p_hw);

   prv_twai_unlock(p_ctrl);
    return ZE_SUCCESS;
}

/** @brief   Abort any pending frame transmission */
ze_err_t ZE_TWAI_TxAbort(inout ze_twai_instance_t rw_ptr p_ctrl) {
    ze_err_t err = ZE_SUCCESS;

    if (!prv_twai_is_open(p_ctrl)) {
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_twai_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        return err;
    }

   twai_ll_set_cmd_abort_tx(p_ctrl->p_hw);

   prv_twai_unlock(p_ctrl);
    return ZE_SUCCESS;
}

/** @brief   Read and clear pending TWAI hardware interrupt flags (TWAI_LL_INTR_*) */
ze_err_t ZE_TWAI_IntStatusGet(inout ze_twai_instance_t rw_ptr p_ctrl, out uint32_t rw_ptr p_intr_flags) {
    if (!prv_twai_is_open(p_ctrl) || IS_NULL(p_intr_flags)) {
        return ZE_ERR_INVALID_ARG;
    }

    *p_intr_flags = twai_ll_get_and_clear_intrs(p_ctrl->p_hw);
    return ZE_SUCCESS;
}

/** @brief   Close TWAI controller, enter reset mode, and disable peripheral clock */
ze_err_t ZE_TWAI_Close(inout ze_twai_instance_t rw_ptr p_ctrl) {
    if (!prv_twai_is_open(p_ctrl)) {
        return ZE_ERR_INVALID_ARG;
    }

   twai_ll_enter_reset_mode (p_ctrl->p_hw);
   twai_ll_set_enabled_intrs(p_ctrl->p_hw, 0U);
    (void)twai_ll_get_and_clear_intrs(p_ctrl->p_hw);
   PERIPH_RCC_ATOMIC() {
       twai_ll_enable_clock    (ZE_TWAI_CONTROLLER_ID, false);
       twai_ll_enable_bus_clock(ZE_TWAI_CONTROLLER_ID, false);
    }

   atomic_store_explicit(&p_ctrl->lock, false, memory_order_release);
    p_ctrl->open = 0U;
    p_ctrl->p_conf = NULL;
    p_ctrl->p_hw = NULL;
    p_ctrl->p_callback = NULL;
    p_ctrl->p_context = NULL;

    return ZE_SUCCESS;
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/