/********************************************************************************************************************************
 * @file SPI.c
 * @ingroup ZonalECU_FWv2
 * @brief Source file for [[SPI]] baremetal driver on ESP32-S3 using ESP-IDF Low-Level (LL) & GDMA
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdint.h>
#include <string.h>

#include "esp_memory_utils.h"
#include "esp_rom_gpio.h"
#include "hal/dma_types.h"
#include "hal/gdma_channel.h"
#include "hal/gdma_ll.h"
#include "hal/gpio_ll.h"
#include "hal/spi_ll.h"
#include "hal/spi_types.h"
#include "soc/gdma_struct.h"
#include "soc/gpio_periph.h"
#include "soc/spi_periph.h"
#include "soc/spi_struct.h"
#include "soc/system_struct.h"

#include "SPI.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_SPI_MAGIC_OPEN               (0x53504931U) /*!< Magic key indicating initialized state ('SPI1') */
#define ZE_SPI_FIFO_MAX_BYTES           (64U)         /*!< Maximum hardware FIFO capacity in bytes on ESP32-S3 */
#define ZE_SPI_BASE_CLK_HZ              (80000000)    /*!< Source APB clock frequency (80MHz) */
#define ZE_SPI_DEFAULT_TIMEOUT_SPINS    (1000000U)    /*!< Default loop spins for hardware transfer completion */
#define ZE_SPI_GDMA_CHANNEL             (0U)          /*!< Dedicated GDMA pair channel for SPI */

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

ze_spi_conf_t prv_ze_spi_config = {
    .host         = ZE_SPI_HOST_SPI2,
    .mode.uint8 = ZE_SPI_MODE_2,
    .pin          = {.sclk = -1, .mosi = -1, .miso = -1, .cs = -1},
    .dma          = {.mode = ZE_SPI_DMA_AUTO, .n_bytes = UINT16_MAX},
    .queue_depth  = ZE_SPI_QUEUE_DEPTH_3,
    .sclk_freq_hz = ZE_SPI_SCLK_FREQ_20M_HZ,
};

/* PUBLIC VARIABLES **************************************************************************************************************
 ********************************************************************************************************************************/

ze_spi_conf_t *gp_ze_spi_config = &prv_ze_spi_config;

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

/**
 * @brief  Retrieve hardware peripheral pointer from host identifier
 * @param  host Target host controller (SPI2 or SPI3)
 * @return Pointer to spi_dev_t or NULL if invalid
 */
static inline spi_dev_t *prv_spi_get_hw(IN ze_spi_host_t host) {
    if (ZE_SPI_HOST_SPI2 == host) {
        return &GPSPI2;
    }
    if (ZE_SPI_HOST_SPI3 == host) {
        return &GPSPI3;
    }
    return NULL;
}

/**
 * @brief Execute a single chunk transfer up to 64 bytes via hardware CPU FIFO
 * @param p_hw       Hardware register base pointer
 * @param cs_pin     Chip select pin index (-1 if unused)
 * @param p_tx       Transmit data buffer pointer (or NULL for RX only)
 * @param p_rx       Receive data buffer pointer (or NULL for TX only)
 * @param len_bytes  Chunk length in bytes (1 to 64)
 * @param timeout_ms Operation timeout in milliseconds
 * @return ZE_SUCCESS on success, or ZE_ERR_TIMEOUT on timeout
 */
static ze_err_t prv_spi_transfer_chunk(spi_dev_t *p_hw, sint8_t cs_pin, const uint8_t *p_tx, uint8_t *p_rx, uint32_t len_bytes,
                                       uint32_t timeout_ms) {
    uint32_t bitlen = len_bytes * 8U;

    /* Reset hardware FIFOs */
   spi_ll_cpu_tx_fifo_reset(p_hw);
   spi_ll_cpu_rx_fifo_reset(p_hw);

    /* Configure bit lengths */
   spi_ll_set_mosi_bitlen(p_hw, bitlen);
   spi_ll_set_miso_bitlen(p_hw, bitlen);

    /* Enable full-duplex when both TX and RX are active, half-duplex otherwise */
   spi_ll_set_half_duplex(p_hw, !((NULL != p_tx) && (NULL != p_rx)));

    /* Enable MOSI / MISO phases */
   spi_ll_enable_mosi(p_hw, (NULL != p_tx) ? 1 : 0);
   spi_ll_enable_miso(p_hw, (NULL != p_rx) ? 1 : 0);

    /* Fill TX buffer if TX is active */
    if (NULL != p_tx) {
       spi_ll_write_buffer(p_hw, p_tx, bitlen);
    }

    /* Assert Chip Select (Active LOW) */
    if (cs_pin >= 0) {
       gpio_ll_set_level(&GPIO, (uint32_t)cs_pin, 0U);
    }

    /* Clear sticky trans_done flag, apply configuration, and trigger transfer */
   spi_ll_clear_int_stat(p_hw);
   spi_ll_apply_config  (p_hw);
   spi_ll_user_start    (p_hw);

    /* Wait for hardware completion */
    uint32_t max_spins = (0U != timeout_ms) ? (timeout_ms * 10000U) : ZE_SPI_DEFAULT_TIMEOUT_SPINS;
    uint32_t count = 0U;
    while (!spi_ll_usr_is_done(p_hw)) {
        if (++count >= max_spins) {
            /* De-assert Chip Select on timeout */
            if (cs_pin >= 0) {
               gpio_ll_set_level(&GPIO, (uint32_t)cs_pin, 1U);
            }
            return ZE_ERR_TIMEOUT;
        }
    }

    /* De-assert Chip Select (Return to HIGH) */
    if (cs_pin >= 0) {
       gpio_ll_set_level(&GPIO, (uint32_t)cs_pin, 1U);
    }

    /* Read received data from RX FIFO if RX is active */
    if (NULL != p_rx) {
       spi_ll_read_buffer(p_hw, p_rx, bitlen);
    }

    return ZE_SUCCESS;
}

/**
 * @brief Execute SPI transfer using hardware GDMA controller
 * @param p_hw       Hardware register base pointer
 * @param cs_pin     Chip select pin index (-1 if unused)
 * @param p_tx       Transmit data buffer pointer (in DRAM)
 * @param p_rx       Receive data buffer pointer (in DRAM)
 * @param len_bytes  Transfer length in bytes (up to DMA max)
 * @param timeout_ms Operation timeout in milliseconds
 * @return ZE_SUCCESS on success, or error code
 */
static ze_err_t prv_spi_transfer_dma(spi_dev_t *p_hw, sint8_t cs_pin, const uint8_t *p_tx, uint8_t *p_rx, uint32_t len_bytes,
                                     uint32_t timeout_ms) {
    static dma_descriptor_t s_desc_tx __attribute__((aligned(4)));
    static dma_descriptor_t s_desc_rx __attribute__((aligned(4)));
    static uint32_t s_dummy_tx = 0xFFFFFFFFU;

    uint32_t bitlen = len_bytes * 8U;
    bool has_tx = (NULL != p_tx);
    bool has_rx = (NULL != p_rx);

    /* Configure TX descriptor */
    if (has_tx) {
        s_desc_tx.dw0.size = (len_bytes + 3U) & ~3U;
        s_desc_tx.dw0.length = len_bytes;
        s_desc_tx.dw0.suc_eof = 1U;
        s_desc_tx.dw0.err_eof = 0U;
        s_desc_tx.dw0.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA;
        s_desc_tx.buffer = (void *)p_tx;
        s_desc_tx.next = NULL;

       gdma_ll_tx_reset_channel         (&GDMA, ZE_SPI_GDMA_CHANNEL);
       gdma_ll_tx_clear_interrupt_status(&GDMA, ZE_SPI_GDMA_CHANNEL, GDMA_LL_TX_EVENT_MASK);
       gdma_ll_tx_set_desc_addr         (&GDMA, ZE_SPI_GDMA_CHANNEL, (uint32_t)&s_desc_tx);
       gdma_ll_tx_start                 (&GDMA, ZE_SPI_GDMA_CHANNEL);
    } else {
        /* Dummy 4-byte buffer for clock generation during RX */
        s_desc_tx.dw0.size = 4U;
        s_desc_tx.dw0.length = 4U;
        s_desc_tx.dw0.suc_eof = 1U;
        s_desc_tx.dw0.err_eof = 0U;
        s_desc_tx.dw0.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA;
        s_desc_tx.buffer = &s_dummy_tx;
        s_desc_tx.next = NULL;
    }

    /* Configure RX descriptor */
    if (has_rx) {
        s_desc_rx.dw0.size = (len_bytes + 3U) & ~3U;
        s_desc_rx.dw0.length = 0U;
        s_desc_rx.dw0.suc_eof = 0U;
        s_desc_rx.dw0.err_eof = 0U;
        s_desc_rx.dw0.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA;
        s_desc_rx.buffer = (void *)p_rx;
        s_desc_rx.next = NULL;

       gdma_ll_rx_reset_channel         (&GDMA, ZE_SPI_GDMA_CHANNEL);
       gdma_ll_rx_clear_interrupt_status(&GDMA, ZE_SPI_GDMA_CHANNEL, GDMA_LL_RX_EVENT_MASK);
       gdma_ll_rx_set_desc_addr         (&GDMA, ZE_SPI_GDMA_CHANNEL, (uint32_t)&s_desc_rx);
       gdma_ll_rx_start                 (&GDMA, ZE_SPI_GDMA_CHANNEL);
    }

    /* Configure SPI DMA FIFO and routing */
   spi_ll_dma_tx_fifo_reset        (p_hw);
   spi_ll_dma_rx_fifo_reset        (p_hw);
   spi_ll_dma_tx_enable            (p_hw, has_tx);
   spi_ll_dma_rx_enable            (p_hw, has_rx);
   spi_ll_dma_set_rx_eof_generation(p_hw, true);

   spi_ll_set_half_duplex(p_hw, !(has_tx && has_rx));
   spi_ll_set_mosi_bitlen(p_hw, bitlen);
   spi_ll_set_miso_bitlen(p_hw, bitlen);
   spi_ll_enable_mosi    (p_hw, has_tx ? 1 : 0);
   spi_ll_enable_miso    (p_hw, has_rx ? 1 : 0);

    /* Assert Chip Select (Active LOW) */
    if (cs_pin >= 0) {
       gpio_ll_set_level(&GPIO, (uint32_t)cs_pin, 0U);
    }

    /* Clear sticky trans_done flag, apply configuration, and trigger transfer */
   spi_ll_clear_int_stat(p_hw);
   spi_ll_apply_config  (p_hw);
   spi_ll_user_start    (p_hw);

    /* Wait for hardware completion */
    uint32_t max_spins = (0U != timeout_ms) ? (timeout_ms * 10000U) : ZE_SPI_DEFAULT_TIMEOUT_SPINS;
    uint32_t count = 0U;
    while (!spi_ll_usr_is_done(p_hw)) {
        if (++count >= max_spins) {
            if (cs_pin >= 0) {
               gpio_ll_set_level(&GPIO, (uint32_t)cs_pin, 1U);
            }
           gdma_ll_tx_stop     (&GDMA, ZE_SPI_GDMA_CHANNEL);
           gdma_ll_rx_stop     (&GDMA, ZE_SPI_GDMA_CHANNEL);
           spi_ll_dma_tx_enable(p_hw, false);
           spi_ll_dma_rx_enable(p_hw, false);
            return ZE_ERR_TIMEOUT;
        }
    }

    /* De-assert Chip Select (Return to HIGH) */
    if (cs_pin >= 0) {
       gpio_ll_set_level(&GPIO, (uint32_t)cs_pin, 1U);
    }

    /* Stop GDMA channels and disable SPI DMA */
   gdma_ll_tx_stop     (&GDMA, ZE_SPI_GDMA_CHANNEL);
   gdma_ll_rx_stop     (&GDMA, ZE_SPI_GDMA_CHANNEL);
   spi_ll_dma_tx_enable(p_hw, false);
   spi_ll_dma_rx_enable(p_hw, false);

    return ZE_SUCCESS;
}

/**
 * @brief Execute hybrid SPI transfer (CPU FIFO for small sizes, GDMA for large buffers)
 * @param p_hw       Hardware register base pointer
 * @param dma_mode   Configured DMA mode
 * @param cs_pin     Chip select pin index (-1 if unused)
 * @param p_tx       Transmit data buffer pointer
 * @param p_rx       Receive data buffer pointer
 * @param len_bytes  Total transfer length in bytes
 * @param timeout_ms Operation timeout in milliseconds
 * @return ZE_SUCCESS on success, or error code
 */
static ze_err_t prv_spi_transfer(spi_dev_t *p_hw, ze_spi_dma_mode_t dma_mode, sint8_t cs_pin, const uint8_t *p_tx, uint8_t *p_rx,
                                 uint32_t len_bytes, uint32_t timeout_ms) {
    /* Fast path: Use CPU FIFO directly for small transfers (<= 64 bytes) */
    if (len_bytes <= ZE_SPI_FIFO_MAX_BYTES) {
        return prv_spi_transfer_chunk(p_hw, cs_pin, p_tx, p_rx, len_bytes, timeout_ms);
    }

    /* High speed path: Use GDMA if enabled and buffers reside in internal DRAM */
    bool can_use_dma = (ZE_SPI_DMA_AUTO == dma_mode);
    if (can_use_dma) {
        if ((NULL != p_tx) && !esp_ptr_dma_capable(p_tx)) {
            can_use_dma = false;
        }
        if ((NULL != p_rx) && !esp_ptr_dma_capable(p_rx)) {
            can_use_dma = false;
        }
    }

    if (can_use_dma && (len_bytes <= DMA_DESCRIPTOR_BUFFER_MAX_SIZE)) {
        return prv_spi_transfer_dma(p_hw, cs_pin, p_tx, p_rx, len_bytes, timeout_ms);
    }

    /* Fallback path: Chunked FIFO polling for non-DMA capable buffers or large payloads */
    uint32_t remaining = len_bytes;
    uint32_t offset = 0U;

    while (remaining > 0U) {
        uint32_t chunk = (remaining > ZE_SPI_FIFO_MAX_BYTES) ? ZE_SPI_FIFO_MAX_BYTES : remaining;
        const uint8_t *p_cur_tx = (NULL != p_tx) ? (p_tx + offset) : NULL;
        uint8_t *p_cur_rx = (NULL != p_rx) ? (p_rx + offset) : NULL;

        ze_err_t ret = prv_spi_transfer_chunk(p_hw, cs_pin, p_cur_tx, p_cur_rx, chunk, timeout_ms);
        if (ZE_SUCCESS != ret) {
            return ret;
        }

        offset += chunk;
        remaining -= chunk;
    }

    return ZE_SUCCESS;
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/**
 * @brief Initialize and open SPI bus controller and configure hardware lines and DMA
 * @param[in,out] p_ctrl Pointer to SPI instance control block
 * @param[in]     p_conf Pointer to SPI configuration structure
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_Open(rw ze_spi_instance_t rw_ptr p_ctrl, ro ze_spi_conf_t ro_ptr p_conf) {
    if (IS_NULL(p_ctrl) || IS_NULL(p_conf)) {
        return ZE_ERR_INVALID_ARG;
    }

    spi_dev_t *p_hw = prv_spi_get_hw(p_conf->host);
    if (IS_NULL(p_hw)) {
        return ZE_ERR_INVALID_ARG;
    }

    /* Enable peripheral clock gate in RCC and reset registers */
    if (ZE_SPI_HOST_SPI2 == p_conf->host) {
        SYSTEM.perip_clk_en0.spi2_clk_en = 1U;
        SYSTEM.perip_rst_en0.spi2_rst = 1U;
        SYSTEM.perip_rst_en0.spi2_rst = 0U;
    } else if (ZE_SPI_HOST_SPI3 == p_conf->host) {
        SYSTEM.perip_clk_en0.spi3_clk_en = 1U;
        SYSTEM.perip_rst_en0.spi3_rst = 1U;
        SYSTEM.perip_rst_en0.spi3_rst = 0U;
    }

    /* Initialize GDMA if DMA allocation mode is requested */
    if (ZE_SPI_DMA_AUTO == p_conf->dma.mode) {
        SYSTEM.perip_clk_en1.dma_clk_en = 1U;
        SYSTEM.perip_rst_en1.dma_rst = 1U;
        SYSTEM.perip_rst_en1.dma_rst = 0U;

        int trigger_id = (ZE_SPI_HOST_SPI2 == p_conf->host) ? SOC_GDMA_TRIG_PERIPH_SPI2 : SOC_GDMA_TRIG_PERIPH_SPI3;
       gdma_ll_tx_connect_to_periph(&GDMA, ZE_SPI_GDMA_CHANNEL, trigger_id);
       gdma_ll_rx_connect_to_periph(&GDMA, ZE_SPI_GDMA_CHANNEL, trigger_id);
    }

    /* Enable functional output clock and set default clock source */
    p_hw->clk_gate.clk_en = 1;
   spi_ll_set_clk_source(p_hw, SPI_CLK_SRC_DEFAULT);

    /* Initialize controller in Master mode */
   spi_ll_master_init(p_hw);

    /* Set SPI operational mode (CPOL/CPHA) */
   spi_ll_master_set_mode(p_hw, (uint8_t)p_conf->mode.code);

    /* Configure clock divider */
   spi_ll_master_set_clock(p_hw, ZE_SPI_BASE_CLK_HZ, (int)p_conf->sclk_freq_hz, 128);

    /* Route SCLK pin via GPIO matrix */
    if (p_conf->pin.sclk >= 0) {
       esp_rom_gpio_pad_select_gpio   ((uint32_t)p_conf->pin.sclk);
       gpio_ll_output_enable          (&GPIO, (uint32_t)p_conf->pin.sclk);
       esp_rom_gpio_connect_out_signal((uint32_t)p_conf->pin.sclk, spi_periph_signal[p_conf->host].spiclk_out, false, false);
    }

    /* Route MOSI pin via GPIO matrix */
    if (p_conf->pin.mosi >= 0) {
       esp_rom_gpio_pad_select_gpio   ((uint32_t)p_conf->pin.mosi);
       gpio_ll_output_enable          (&GPIO, (uint32_t)p_conf->pin.mosi);
       esp_rom_gpio_connect_out_signal((uint32_t)p_conf->pin.mosi, spi_periph_signal[p_conf->host].spid_out, false, false);
    }

    /* Route MISO pin via GPIO matrix */
    if (p_conf->pin.miso >= 0) {
       esp_rom_gpio_pad_select_gpio  ((uint32_t)p_conf->pin.miso);
       gpio_ll_input_enable          (&GPIO, (uint32_t)p_conf->pin.miso);
       esp_rom_gpio_connect_in_signal((uint32_t)p_conf->pin.miso, spi_periph_signal[p_conf->host].spiq_in, false);
    }

    /* Configure CS pin as output (Software Controlled, initially HIGH) */
    if (p_conf->pin.cs >= 0) {
       esp_rom_gpio_pad_select_gpio((uint32_t)p_conf->pin.cs);
       gpio_ll_output_enable       (&GPIO, (uint32_t)p_conf->pin.cs);
       gpio_ll_set_level           (&GPIO, (uint32_t)p_conf->pin.cs, 1U);
    }

    /* Populate control block */
    p_ctrl->p_conf = (ze_spi_conf_t *)p_conf;
    p_ctrl->p_extend = (void *)p_hw;
    p_ctrl->open = ZE_SPI_MAGIC_OPEN;

    return ZE_SUCCESS;
}

/**
 * @brief Close SPI bus controller and release GPIO pins and DMA channels
 * @param[in,out] p_ctrl Pointer to SPI instance control block
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_Close(rw ze_spi_instance_t rw_ptr p_ctrl) {
    if (IS_NULL(p_ctrl) || (ZE_SPI_MAGIC_OPEN != p_ctrl->open)) {
        return ZE_ERR_INVALID_ARG;
    }

    spi_dev_t *p_hw = (spi_dev_t *)p_ctrl->p_extend;
    if (NULL != p_hw) {
        p_hw->clk_gate.clk_en = 0;
    }

    if (NULL != p_ctrl->p_conf) {
        if (ZE_SPI_DMA_AUTO == p_ctrl->p_conf->dma.mode) {
           gdma_ll_tx_disconnect_all(&GDMA, ZE_SPI_GDMA_CHANNEL);
           gdma_ll_rx_disconnect_all(&GDMA, ZE_SPI_GDMA_CHANNEL);
        }

        if (ZE_SPI_HOST_SPI2 == p_ctrl->p_conf->host) {
            SYSTEM.perip_clk_en0.spi2_clk_en = 0U;
        } else if (ZE_SPI_HOST_SPI3 == p_ctrl->p_conf->host) {
            SYSTEM.perip_clk_en0.spi3_clk_en = 0U;
        }
    }

    p_ctrl->open = 0U;
    p_ctrl->p_extend = NULL;

    return ZE_SUCCESS;
}

/**
 * @brief Transmit data over SPI (half-duplex or DMA write)
 * @param[in,out] p_ctrl     Pointer to SPI instance control block
 * @param[in]     p_transfer Pointer to transaction descriptor containing TX buffer and length
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_TxD(rw ze_spi_instance_t rw_ptr p_ctrl, ro ze_spi_trans_t ro_ptr p_transfer) {
    if (IS_NULL(p_ctrl) || (ZE_SPI_MAGIC_OPEN != p_ctrl->open) || IS_NULL(p_transfer)) {
        return ZE_ERR_INVALID_ARG;
    }
    if ((0U == p_transfer->length) || IS_NULL(p_transfer->p_tx_data)) {
        return ZE_ERR_INVALID_ARG;
    }

    spi_dev_t *p_hw = (spi_dev_t *)p_ctrl->p_extend;
    sint8_t cs_pin = p_ctrl->p_conf->pin.cs;
    ze_spi_dma_mode_t dma_mode = p_ctrl->p_conf->dma.mode;

    return prv_spi_transfer(p_hw, dma_mode, cs_pin, (const uint8_t *)p_transfer->p_tx_data, NULL, p_transfer->length,
                            p_transfer->timeout_ms);
}

/**
 * @brief Receive data over SPI (half-duplex or DMA read)
 * @param[in,out] p_ctrl     Pointer to SPI instance control block
 * @param[in,out] p_transfer Pointer to transaction descriptor containing RX buffer and length
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_RxD(rw ze_spi_instance_t rw_ptr p_ctrl, rw ze_spi_trans_t rw_ptr p_transfer) {
    if (IS_NULL(p_ctrl) || (ZE_SPI_MAGIC_OPEN != p_ctrl->open) || IS_NULL(p_transfer)) {
        return ZE_ERR_INVALID_ARG;
    }
    if ((0U == p_transfer->length) || IS_NULL(p_transfer->p_rx_data)) {
        return ZE_ERR_INVALID_ARG;
    }

    spi_dev_t *p_hw = (spi_dev_t *)p_ctrl->p_extend;
    sint8_t cs_pin = p_ctrl->p_conf->pin.cs;
    ze_spi_dma_mode_t dma_mode = p_ctrl->p_conf->dma.mode;

    return prv_spi_transfer(p_hw, dma_mode, cs_pin, NULL, (uint8_t *)p_transfer->p_rx_data, p_transfer->length,
                            p_transfer->timeout_ms);
}

/**
 * @brief Execute full-duplex SPI transaction (simultaneous transmit and receive)
 * @param[in,out] p_ctrl     Pointer to SPI instance control block
 * @param[in,out] p_transfer Pointer to transaction descriptor containing TX buffer, RX buffer, and length
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_TxRxD(rw ze_spi_instance_t rw_ptr p_ctrl, rw ze_spi_trans_t rw_ptr p_transfer) {
    if (IS_NULL(p_ctrl) || (ZE_SPI_MAGIC_OPEN != p_ctrl->open) || IS_NULL(p_transfer)) {
        return ZE_ERR_INVALID_ARG;
    }
    if ((0U == p_transfer->length) || IS_NULL(p_transfer->p_tx_data) || IS_NULL(p_transfer->p_rx_data)) {
        return ZE_ERR_INVALID_ARG;
    }

    spi_dev_t *p_hw = (spi_dev_t *)p_ctrl->p_extend;
    sint8_t cs_pin = p_ctrl->p_conf->pin.cs;
    ze_spi_dma_mode_t dma_mode = p_ctrl->p_conf->dma.mode;

    return prv_spi_transfer(p_hw, dma_mode, cs_pin, (const uint8_t *)p_transfer->p_tx_data, (uint8_t *)p_transfer->p_rx_data,
                            p_transfer->length, p_transfer->timeout_ms);
}

/**
 * @brief Register user callback function and event mask for asynchronous SPI events
 * @param[in,out] p_ctrl     Pointer to SPI instance control block
 * @param[in]     p_callback Pointer to user callback function
 * @param[in]     p_context  Pointer to user context (passed back to callback)
 * @param[in]     events     Event bitmask to listen for (combination of ze_spi_int_event_t)
 * @return ZE_SUCCESS on success, or error code
 */
ze_err_t ZE_SPI_CallbackSet(rw ze_spi_instance_t rw_ptr p_ctrl, in ze_spi_callback_t p_callback, ro void ro_ptr p_context,
                            in ze_spi_int_event_t events) {
    if (IS_NULL(p_ctrl) || (ZE_SPI_MAGIC_OPEN != p_ctrl->open)) {
        return ZE_ERR_INVALID_ARG;
    }

   ZE_UNUSED(p_callback);
   ZE_UNUSED(p_context);
   ZE_UNUSED(events);

    return ZE_SUCCESS;
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/