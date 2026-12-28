/********************************************************************************************************************************
 * @file SPI.h
 * @ingroup ZonalECU_FWv2
 * @brief Header file for [[SPI]]
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __ESP_SPI_B_SPI_H__
#define __ESP_SPI_B_SPI_H__

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include "Common/Base/All.h"
#include "Common/Error/All.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_HEADER

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define NUM_CONCAT(x, y, z)    x##y##z##U

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief Hardware SPI Host controller identifiers on ESP32-S3 */
typedef enum ze_spi_host_e {
    ZE_SPI_HOST_SPI2 = 1, /*!< SPI2_HOST (FSPI) - Primary general-purpose SPI controller on ESP32-S3 */
    ZE_SPI_HOST_SPI3 = 2, /*!< SPI3_HOST (HSPI) - Secondary general-purpose SPI controller */
} ze_spi_host_t;

/** @brief Clock polarity (CPOL) configuration */
typedef enum ze_spi_cpol_e {
    ZE_SPI_CPOL_LOW  = 0, /*!< Clock signal is idle at LOW level */
    ZE_SPI_CPOL_HIGH = 1, /*!< Clock signal is idle at HIGH level */
} ze_spi_cpol_t;

/** @brief Clock phase (CPHA) configuration */
typedef enum ze_spi_cpha_e {
    ZE_SPI_CPHA_FIRST_EDGE  = 0, /*!< Data sampled on leading clock edge */
    ZE_SPI_CPHA_SECOND_EDGE = 1, /*!< Data sampled on trailing clock edge */
} ze_spi_cpha_t;

/** @brief Standard SPI operational mode (CPOL/CPHA combination) */
typedef enum ze_spi_mode_code_e {
    ZE_SPI_MODE_0 = 0, /*!< CPOL=0, CPHA=0: Idle LOW, sample on leading rising edge (Standard W5500) */
    ZE_SPI_MODE_1 = 1, /*!< CPOL=0, CPHA=1: Idle LOW, sample on trailing falling edge */
    ZE_SPI_MODE_2 = 2, /*!< CPOL=1, CPHA=0: Idle HIGH, sample on leading falling edge */
    ZE_SPI_MODE_3 = 3, /*!< CPOL=1, CPHA=1: Idle HIGH, sample on trailing rising edge (Supported by W5500) */
} ze_spi_mode_code_t;

/** @brief SPI hardware interrupt and callback event flags */
typedef enum ze_spi_interrupt_event_e {
    ZE_SPI_EVENT_NONE       = 0U,        /*!< No event */
    ZE_SPI_EVENT_TX_DONE    = (1U << 0), /*!< Transmit finished (TX buffer transmitted) */
    ZE_SPI_EVENT_RX_DONE    = (1U << 1), /*!< Receive finished (RX buffer populated) */
    ZE_SPI_EVENT_TRANS_DONE = (1U << 2), /*!< Full-duplex transaction completed */
    ZE_SPI_EVENT_TX_EMPTY   = (1U << 3), /*!< Hardware TX FIFO empty */
    ZE_SPI_EVENT_RX_FULL    = (1U << 4), /*!< Hardware RX FIFO full */
    ZE_SPI_EVENT_ERROR      = (1U << 5), /*!< Bus error, descriptor error, or timeout */
} ze_spi_int_event_t;

/** @brief SPI operational mode container (Supports standard mode code or bitfields) */
typedef union ze_spi_mode_un {
    struct {
        ze_spi_cpha_t cpha : 1; /*!< Bit 0: Clock phase */
        ze_spi_cpol_t cpol : 1; /*!< Bit 1: Clock polarity */
    };
    ze_spi_mode_code_t code; /*!< Combined standard mode code (ZE_SPI_MODE_0 .. 3) */
    uint8_t            uint8;
} ze_spi_mode_t;

/** @brief Controller role */
typedef enum ze_spi_role_e {
    ZE_SPI_ROLE_MASTER = 0, /*!< Controller operates as SPI Master */
    ZE_SPI_ROLE_SLAVE  = 1, /*!< Controller operates as SPI Slave */
} ze_spi_role_t;

/** @brief DMA controller allocation mode on ESP32-S3 */
typedef enum ze_spi_dma_mode_e {
    ZE_SPI_DMA_DISABLED = 0, /*!< DMA disabled: Maximum transfer bounded to hardware FIFO (64 bytes) */
    ZE_SPI_DMA_AUTO     = 1, /*!< Automatic GDMA channel allocation on ESP32-S3 for large transfers */
} ze_spi_dma_mode_t;

/** @brief DMA configuration descriptor combining allocation mode and maximum buffer size */
typedef struct ze_spi_dma_conf_st {
    ze_spi_dma_mode_t mode : 8; /*!< DMA allocation mode (ZE_SPI_DMA_AUTO or ZE_SPI_DMA_DISABLED) */
    uint32_t n_bytes : 24;      /*!< Maximum DMA transfer buffer capacity in bytes (up to 16MB) */
} ze_spi_dma_conf_t;

/** @brief Standard SCLK frequencies for SPI peripherals (up to 80MHz on ESP32-S3) */
typedef enum ze_spi_sclk_freq_e {
    ZE_SPI_SCLK_FREQ_1K_HZ   = NUM_CONCAT(, 1, 000),
    ZE_SPI_SCLK_FREQ_5K_HZ   = NUM_CONCAT(, 5, 000),
    ZE_SPI_SCLK_FREQ_10K_HZ  = NUM_CONCAT(, 10, 000),
    ZE_SPI_SCLK_FREQ_15K_HZ  = NUM_CONCAT(, 15, 000),
    ZE_SPI_SCLK_FREQ_20K_HZ  = NUM_CONCAT(, 20, 000),
    ZE_SPI_SCLK_FREQ_25K_HZ  = NUM_CONCAT(, 25, 000),
    ZE_SPI_SCLK_FREQ_50K_HZ  = NUM_CONCAT(, 50, 000),
    ZE_SPI_SCLK_FREQ_100K_HZ = NUM_CONCAT(, 100, 000),
    ZE_SPI_SCLK_FREQ_250K_HZ = NUM_CONCAT(, 250, 000),
    ZE_SPI_SCLK_FREQ_500K_HZ = NUM_CONCAT(, 500, 000),
    ZE_SPI_SCLK_FREQ_800K_HZ = NUM_CONCAT(, 800, 000),
    ZE_SPI_SCLK_FREQ_1M_HZ   = NUM_CONCAT(1, 000, 000),
    ZE_SPI_SCLK_FREQ_2M5_HZ  = NUM_CONCAT(2, 500, 000),
    ZE_SPI_SCLK_FREQ_5M_HZ   = NUM_CONCAT(5, 000, 000),
    ZE_SPI_SCLK_FREQ_10M_HZ  = NUM_CONCAT(10, 000, 000),
    ZE_SPI_SCLK_FREQ_15M_HZ  = NUM_CONCAT(15, 000, 000),
    ZE_SPI_SCLK_FREQ_20M_HZ  = NUM_CONCAT(20, 000, 000),
    ZE_SPI_SCLK_FREQ_25M_HZ  = NUM_CONCAT(25, 000, 000),
    ZE_SPI_SCLK_FREQ_30M_HZ  = NUM_CONCAT(30, 000, 000),
    ZE_SPI_SCLK_FREQ_40M_HZ  = NUM_CONCAT(40, 000, 000),
    ZE_SPI_SCLK_FREQ_50M_HZ  = NUM_CONCAT(50, 000, 000),
    ZE_SPI_SCLK_FREQ_60M_HZ  = NUM_CONCAT(60, 000, 000),
    ZE_SPI_SCLK_FREQ_80M_HZ  = NUM_CONCAT(80, 000, 000),
} ze_spi_sclk_freq_t;

/** @brief Transaction queue depth for pending asynchronous / pipelined transfers */
typedef enum ze_spi_queue_mode_e {
    ZE_SPI_QUEUE_DEPTH_1 = 1U, /*!< 1 transaction: Sequential / blocking transfer mode */
    ZE_SPI_QUEUE_DEPTH_2 = 2U, /*!< 2 transactions: Minimal double-buffering pipeline */
    ZE_SPI_QUEUE_DEPTH_3 = 3U, /*!< 3 transactions: Recommended baseline for GDMA streaming */
    ZE_SPI_QUEUE_DEPTH_4 = 4U, /*!< 4 transactions queued */
    ZE_SPI_QUEUE_DEPTH_5 = 5U, /*!< 5 transactions queued */
    ZE_SPI_QUEUE_DEPTH_6 = 6U, /*!< 6 transactions queued */
    ZE_SPI_QUEUE_DEPTH_7 = 7U, /*!< 7 transactions: Maximum recommended queue capacity on ESP-IDF */
} ze_spi_queue_mode_t;

/** @brief SPI bus configuration struct (shared hardware bus & DMA) */
typedef struct ze_spi_bus_conf_st {
    ze_spi_host_t       host;         /*!< Hardware SPI controller (SPI2 or SPI3) */
    ze_spi_mode_t       mode;         /*!< SPI mode (0, 1, 2, or 3) */
    struct {
        sint8_t             sclk;     /*!< Serial Clock GPIO number (-1 if unused) */
        sint8_t             mosi;     /*!< Master Out Slave In GPIO number (-1 if unused) */
        sint8_t             miso;     /*!< Master In Slave Out GPIO number (-1 if unused) */
        sint8_t             cs;       /*!< Dedicated Chip Select (SCS) GPIO number (-1 if unused) */
    } pin;                           /*!< Pin mapping configuration for SPI bus and slave select */
    ze_spi_dma_conf_t   dma;          /*!< DMA channel allocation and buffer size configuration */
    ze_spi_queue_mode_t queue_depth;  /*!< Transaction queue depth (1 to 7) */
    ze_spi_sclk_freq_t  sclk_freq_hz; /*!< SCLK clock speed in Hz */
} ze_spi_conf_t;

typedef struct ze_spi_bus_instance_st {
    uint32_t open;
    ze_spi_conf_t *p_conf;
    void *p_extend;
} ze_spi_instance_t;

/**
 * @brief Prototype for SPI asynchronous event callback function
 * @param[in,out] p_ctrl    Pointer to SPI instance control block
 * @param[in]     event     Event bitmask triggered (one or more ze_spi_int_event_t)
 * @param[in,out] p_context User context pointer passed during callback registration
 */
typedef void (*ze_spi_callback_t)(rw ze_spi_instance_t rw_ptr p_ctrl, in ze_spi_int_event_t event, rw void rw_ptr p_context);

/** @brief SPI transaction descriptor for full-duplex and DMA transfer */
typedef struct ze_spi_trans_st {
    in  void     ro_ptr p_tx_data;  /*!< Transmit data buffer (word-aligned DRAM buffer if DMA used) */
    out void     rw_ptr p_rx_data;  /*!< Receive data buffer (word-aligned DRAM buffer if DMA used) */
        uint32_t        length;     /*!< Transfer length in bytes */
        uint32_t        timeout_ms; /*!< Timeout in milliseconds */
} ze_spi_trans_t;

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

extern ze_spi_conf_t *gp_ze_spi_config;

/* SHARED VARIABLES **************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/**
 * @brief Initialize and open SPI bus controller and configure hardware lines and DMA
 * @param[in,out] p_ctrl Pointer to SPI instance control block
 * @param[in]     p_conf Pointer to SPI configuration structure
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_Open(rw ze_spi_instance_t rw_ptr p_ctrl, ro ze_spi_conf_t ro_ptr p_conf);

/**
 * @brief Close SPI bus controller and release GPIO pins and DMA channels
 * @param[in,out] p_ctrl Pointer to SPI instance control block
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_Close(rw ze_spi_instance_t rw_ptr p_ctrl);

/**
 * @brief Transmit data over SPI (half-duplex or DMA write)
 * @param[in,out] p_ctrl     Pointer to SPI instance control block
 * @param[in]     p_transfer Pointer to transaction descriptor containing TX buffer and length
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_TxD(rw ze_spi_instance_t rw_ptr p_ctrl, ro ze_spi_trans_t ro_ptr p_transfer);

/**
 * @brief Receive data over SPI (half-duplex or DMA read)
 * @param[in,out] p_ctrl     Pointer to SPI instance control block
 * @param[in,out] p_transfer Pointer to transaction descriptor containing RX buffer and length
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_RxD(rw ze_spi_instance_t rw_ptr p_ctrl, rw ze_spi_trans_t rw_ptr p_transfer);

/**
 * @brief Execute full-duplex SPI transaction (simultaneous transmit and receive)
 * @param[in,out] p_ctrl     Pointer to SPI instance control block
 * @param[in,out] p_transfer Pointer to transaction descriptor containing TX buffer, RX buffer, and length
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_TxRxD(rw ze_spi_instance_t rw_ptr p_ctrl, rw ze_spi_trans_t rw_ptr p_transfer);

/**
 * @brief Register user callback function and event mask for asynchronous SPI events
 * @param[in,out] p_ctrl     Pointer to SPI instance control block
 * @param[in]     p_callback Pointer to user callback function
 * @param[in]     p_context  Pointer to user context (passed back to callback)
 * @param[in]     events     Event bitmask to listen for (combination of ze_spi_int_event_t)
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_CallbackSet(rw ze_spi_instance_t rw_ptr p_ctrl, in ze_spi_callback_t p_callback, ro void ro_ptr p_context,
                            in ze_spi_int_event_t events);

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_FOOTER

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __ESP_SPI_B_SPI_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/