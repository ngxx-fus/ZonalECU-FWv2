/********************************************************************************************************************************
 * @file TWAI.h
 * @ingroup ZonalECU_FWv2
 * @brief Bare-metal TWAI (CAN 2.0A / 2.0B) driver interface over ESP-IDF LL (twai_ll)
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __TWAI_H__
#define __TWAI_H__

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include "Common/Atomic/All.h"
#include "Common/Base/All.h"
#include "Common/Error/All.h"
#include "soc/twai_struct.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_HEADER

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_TWAI_CLASSIC_MAX_DLC       (8U)           /*!< Maximum payload length in bytes for Classic CAN 2.0 */
#define ZE_TWAI_STD_ID_MASK           (0x7FFUL)      /*!< CAN 2.0A: 11-bit standard identifier mask */
#define ZE_TWAI_EXT_ID_MASK           (0x1FFFFFFFUL) /*!< CAN 2.0B: 29-bit extended identifier mask */
#define ZE_TWAI_FILTER_ACCEPT_ALL     (0xFFFFFFFFUL) /*!< Acceptance mask value accepting all CAN IDs */
#define ZE_TWAI_DEFAULT_TIMEOUT_MS    (50U)          /*!< Default TX completion timeout in milliseconds */
#define ZE_TWAI_DEFAULT_LOCK_US       (100000U)      /*!< Default atomic lock timeout in microseconds */

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief CAN identifier format (2.0A vs 2.0B) */
typedef enum ze_twai_id_format_e {
    ZE_TWAI_ID_STD = 0U, /*!< CAN 2.0A (11-bit standard identifier) */
    ZE_TWAI_ID_EXT = 1U, /*!< CAN 2.0B (29-bit extended identifier) */
} ze_twai_id_format_t;

/** @brief CAN frame type (Data vs Remote) */
typedef enum ze_twai_frame_type_e {
    ZE_TWAI_FRAME_DATA   = 0U, /*!< Standard data frame */
    ZE_TWAI_FRAME_REMOTE = 1U, /*!< Remote Transmission Request (RTR) frame */
} ze_twai_frame_type_t;

/** @brief TWAI transmission behavior flags */
typedef enum ze_twai_tx_mode_e {
    ZE_TWAI_TX_NORMAL           = 0U, /*!< Normal transmission with hardware auto-retransmission */
    ZE_TWAI_TX_SINGLE_SHOT      = 1U, /*!< Single-shot transmission (no auto-retransmit on error) */
    ZE_TWAI_TX_SELF_RX          = 2U, /*!< Self-reception request (echo back to own RX FIFO) */
    ZE_TWAI_TX_SELF_SINGLE_SHOT = 3U, /*!< Combined single-shot and self-reception */
} ze_twai_tx_mode_t;

/** @brief TWAI hardware operating mode */
typedef enum ze_twai_mode_e {
    ZE_TWAI_MODE_NORMAL      = 0U, /*!< Normal bus participation with ACK */
    ZE_TWAI_MODE_NO_ACK      = 1U, /*!< Transmit without requiring ACK (useful for self-test) */
    ZE_TWAI_MODE_LISTEN_ONLY = 2U, /*!< Silent bus monitor (no TX or ACK) */
    ZE_TWAI_MODE_LOOPBACK    = 3U, /*!< Internal/external loopback with self-reception */
} ze_twai_mode_t;

/** @brief Standard TWAI bus bitrates in bps */
typedef enum ze_twai_bitrate_e {
    ZE_TWAI_BITRATE_25K   = 25000U,   /*!< 25 kbps */
    ZE_TWAI_BITRATE_50K   = 50000U,   /*!< 50 kbps */
    ZE_TWAI_BITRATE_100K  = 100000U,  /*!< 100 kbps */
    ZE_TWAI_BITRATE_125K  = 125000U,  /*!< 125 kbps */
    ZE_TWAI_BITRATE_250K  = 250000U,  /*!< 250 kbps */
    ZE_TWAI_BITRATE_500K  = 500000U,  /*!< 500 kbps */
    ZE_TWAI_BITRATE_800K  = 800000U,  /*!< 800 kbps */
    ZE_TWAI_BITRATE_1000K = 1000000U, /*!< 1 Mbps */
} ze_twai_bitrate_t;

/** @brief TWAI controller error state */
typedef enum ze_twai_err_state_e {
    ZE_TWAI_ERR_ACTIVE  = 0U, /*!< Error active (TEC/REC < EWL) */
    ZE_TWAI_ERR_WARNING = 1U, /*!< Error warning (TEC/REC >= EWL and < 128) */
    ZE_TWAI_ERR_PASSIVE = 2U, /*!< Error passive (TEC/REC >= 128) */
    ZE_TWAI_ERR_BUS_OFF = 3U, /*!< Bus-off (node offline until recovery) */
} ze_twai_err_state_t;

/** @brief TWAI CAN 2.0A / 2.0B frame descriptor */
typedef struct ze_twai_frame_st {
    rw uint32_t             identifier;                        /*!< 11-bit (2.0A) or 29-bit (2.0B) CAN ID */
    rw ze_twai_id_format_t  id_format;                         /*!< Standard (11-bit) or Extended (29-bit) ID */
    rw ze_twai_frame_type_t frame_type;                        /*!< Data or Remote (RTR) frame */
    rw ze_twai_tx_mode_t    tx_mode;                           /*!< TX command mode (ignored on receive) */
    rw uint8_t              dlc;                               /*!< Data Length Code (0..8) */
    union {
        rw uint8_t              u8  [ZE_TWAI_CLASSIC_MAX_DLC]; /*!< Byte-wise payload access */
        rw uint32_t             u32 [2];                       /*!< Word-wise payload access */
    } data;
} ze_twai_frame_t;

/** @brief TWAI hardware acceptance filter configuration */
typedef struct ze_twai_filter_st {
    rw uint32_t acc_code;      /*!< 32-bit acceptance code register value */
    rw uint32_t acc_mask;      /*!< 32-bit acceptance mask (1 = don't care, 0xFFFFFFFF accepts all) */
    rw bool     single_filter; /*!< True for single 32-bit filter, false for dual 16-bit filter */
} ze_twai_filter_t;

/** @brief TWAI controller configuration structure */
typedef struct ze_twai_conf_st {
    struct {
        rw sint8_t           ctx;         /*!< CAN TX GPIO pin */
        rw sint8_t           crx;         /*!< CAN RX GPIO pin */
    } pin;
    rw ze_twai_bitrate_t bit_rate;        /*!< Bus bitrate in bps */
    rw ze_twai_mode_t    mode;            /*!< Controller operating mode */
    rw ze_twai_filter_t  filter;          /*!< Acceptance filter (acc_mask=0 defaults to accept all) */
    rw bool              triple_sampling; /*!< Enable 3x bit sampling (recommended at <= 125 kbps) */
    rw uint32_t          tx_timeout_ms;   /*!< FrameSend poll timeout in ms (0 uses default) */
    rw uint32_t          lock_timeout_us; /*!< Atomic lock timeout in us (0 uses default) */
} ze_twai_conf_t;

/** @brief Live TWAI controller status and diagnostic counters */
typedef struct ze_twai_info_st {
    rw ze_twai_bitrate_t   bit_rate;      /*!< Active bus bitrate in bps */
    rw ze_twai_mode_t      mode;          /*!< Active operating mode */
    rw ze_twai_err_state_t err_state;     /*!< Current CAN error state (Active/Warning/Passive/Bus-Off) */
    rw uint32_t            tx_err_cnt;    /*!< Transmit Error Counter (TEC) */
    rw uint32_t            rx_err_cnt;    /*!< Receive Error Counter (REC) */
    rw uint32_t            rx_msg_count;  /*!< Number of unread frames in RX FIFO */
    rw uint32_t            hw_status;     /*!< Raw TWAI_LL_STATUS_* bitmask */
    rw bool                is_bus_off;    /*!< True if controller is in Bus-Off state */
    rw bool                is_rx_overrun; /*!< True if RX FIFO overrun occurred */
} ze_twai_info_t;

/** @brief Forward declaration of TWAI instance control block */
typedef struct ze_twai_instance_st ze_twai_instance_t;

/** @brief   Prototype for optional TWAI interrupt/event notification callback
 *  @param   p_ctrl    Pointer to TWAI instance control block
 *  @param   p_context User context pointer passed during callback registration */
typedef void (*ze_twai_callback_t)(inout ze_twai_instance_t rw_ptr p_ctrl, rw void rw_ptr p_context);

/** @brief Statically allocated TWAI controller instance (zero heap, RTOS-independent) */
struct ze_twai_instance_st {
    rw uint32_t           open;       /*!< Magic key indicating initialized instance */
    ro ze_twai_conf_t *p_conf;        /*!< Pointer to active configuration */
    rw twai_dev_t *p_hw;              /*!< Bare-metal TWAI peripheral register base */
    rw ze_atomic_bool_t   lock;       /*!< Pure C11 atomic spinlock */
    rw ze_twai_callback_t p_callback; /*!< Optional user callback */
    rw void *p_context;               /*!< User context forwarded to p_callback */
};

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED VARIABLES **************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Initialize TWAI hardware, GPIO matrix (CTX/CRX), bus timing, filter, and mode
 *  @param   p_ctrl Pointer to TWAI instance control block
 *  @param   p_conf Pointer to read-only TWAI configuration
 *  @retval  ZE_SUCCESS            Controller initialized and online
 *  @retval  ZE_ERR_INVALID_ARG    Invalid pointer, pin, or unsupported bitrate
 *  @retval  ZE_ERR_ALREADY_OPENED Instance is already open */
ze_err_t ZE_TWAI_Open(inout ze_twai_instance_t rw_ptr p_ctrl, ro ze_twai_conf_t ro_ptr p_conf);

/** @brief   Reconfigure TWAI bus timing, filter, and mode safely via hardware reset mode
 *  @param   p_ctrl Pointer to initialized TWAI instance control block
 *  @param   p_conf Pointer to new TWAI configuration
 *  @retval  ZE_SUCCESS         Controller reconfigured
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer, instance not open, or unsupported bitrate
 *  @retval  ZE_ERR_TIMEOUT     Atomic lock timed out */
ze_err_t ZE_TWAI_Reconfig(inout ze_twai_instance_t rw_ptr p_ctrl, ro ze_twai_conf_t ro_ptr p_conf);

/** @brief   Read live TWAI status, error state, TEC/REC counters, and RX FIFO count
 *  @param   p_ctrl Pointer to initialized TWAI instance control block
 *  @param   p_info Output status/info structure
 *  @retval  ZE_SUCCESS         Status retrieved
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer or instance not open */
ze_err_t ZE_TWAI_InfoRead(inout ze_twai_instance_t rw_ptr p_ctrl, out ze_twai_info_t rw_ptr p_info);

/** @brief   Transmit a Classic CAN 2.0A or 2.0B frame (polling TX buffer & completion)
 *  @param   p_ctrl     Pointer to initialized TWAI instance control block
 *  @param   p_tx_frame Pointer to frame descriptor to transmit
 *  @retval  ZE_SUCCESS           Frame transmitted successfully
 *  @retval  ZE_ERR_INVALID_ARG   Invalid pointer, DLC > 8, or instance not open
 *  @retval  ZE_ERR_INVALID_STATE Controller is in Bus-Off state
 *  @retval  ZE_ERR_TIMEOUT       TX buffer busy or transmission timed out */
ze_err_t ZE_TWAI_FrameSend(inout ze_twai_instance_t rw_ptr p_ctrl, ro ze_twai_frame_t ro_ptr p_tx_frame);

/** @brief   Receive one Classic CAN 2.0A or 2.0B frame from hardware RX FIFO (non-blocking)
 *  @param   p_ctrl     Pointer to initialized TWAI instance control block
 *  @param   p_rx_frame Output frame descriptor
 *  @retval  ZE_SUCCESS         Frame received from RX FIFO
 *  @retval  ZE_ERR_NOT_FOUND   RX FIFO is empty
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer or instance not open */
ze_err_t ZE_TWAI_FrameReceive(inout ze_twai_instance_t rw_ptr p_ctrl, out ze_twai_frame_t rw_ptr p_rx_frame);

/** @brief   Register an optional user callback and context for TWAI notifications
 *  @param   p_ctrl     Pointer to initialized TWAI instance control block
 *  @param   p_callback Callback function pointer (NULL to unregister)
 *  @param   p_context  User context pointer forwarded to callback
 *  @retval  ZE_SUCCESS         Callback updated
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open */
ze_err_t ZE_TWAI_CallBackSet(inout ze_twai_instance_t rw_ptr p_ctrl, in ze_twai_callback_t p_callback, rw void rw_ptr p_context);

/** @brief   Update hardware acceptance filter while temporarily entering reset mode
 *  @param   p_ctrl   Pointer to initialized TWAI instance control block
 *  @param   p_filter Pointer to acceptance filter configuration
 *  @retval  ZE_SUCCESS         Filter updated
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer or instance not open */
ze_err_t ZE_TWAI_FilterSet(inout ze_twai_instance_t rw_ptr p_ctrl, ro ze_twai_filter_t ro_ptr p_filter);

/** @brief   Initiate Bus-Off recovery by resetting TEC/REC and exiting reset mode
 *  @param   p_ctrl Pointer to initialized TWAI instance control block
 *  @retval  ZE_SUCCESS         Bus-Off recovery started
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open */
ze_err_t ZE_TWAI_BusRecover(inout ze_twai_instance_t rw_ptr p_ctrl);

/** @brief   Drain all pending frames in RX FIFO and clear Data Overrun status
 *  @param   p_ctrl Pointer to initialized TWAI instance control block
 *  @retval  ZE_SUCCESS         RX FIFO cleared
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open */
ze_err_t ZE_TWAI_RxClear(inout ze_twai_instance_t rw_ptr p_ctrl);

/** @brief   Abort any pending frame transmission
 *  @param   p_ctrl Pointer to initialized TWAI instance control block
 *  @retval  ZE_SUCCESS         TX abort command issued
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open */
ze_err_t ZE_TWAI_TxAbort(inout ze_twai_instance_t rw_ptr p_ctrl);

/** @brief   Read and clear pending TWAI hardware interrupt flags (TWAI_LL_INTR_*)
 *  @param   p_ctrl       Pointer to initialized TWAI instance control block
 *  @param   p_intr_flags Output bitmask of cleared interrupt flags
 *  @retval  ZE_SUCCESS         Interrupt flags read and cleared
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer or instance not open */
ze_err_t ZE_TWAI_IntStatusGet(inout ze_twai_instance_t rw_ptr p_ctrl, out uint32_t rw_ptr p_intr_flags);

/** @brief   Close TWAI controller, enter reset mode, and disable peripheral clock
 *  @param   p_ctrl Pointer to initialized TWAI instance control block
 *  @retval  ZE_SUCCESS         Controller closed cleanly
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open */
ze_err_t ZE_TWAI_Close(inout ze_twai_instance_t rw_ptr p_ctrl);

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_FOOTER

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __TWAI_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/