/********************************************************************************************************************************
 * @file SPI.c
 * @ingroup FW_ESP
 * @brief Source file for [[ESP-SPI]] master wrapper
 * @details
 *      Reference: ESP32-S3 TRM v1.8, chapter 30 (SPI Controller).
 *      - Host: GP-SPI2 (SPI2_HOST). Only GP-SPI2 reaches the IO MUX pins (CS0 10, D 11, CLK 12, Q 13, Table 6.12-1);
 *        GP-SPI3 always goes through the GPIO matrix (30.9). The IO MUX path has no timing adjustment (30.8).
 *      - Frame: half-duplex, CMD (0 bit) + ADDR (addr_bits) + DOUT or DIN (30.5.8.4). Writes are ADDR + DOUT,
 *        reads are ADDR + DIN. Full-duplex is 1-bit only and normally runs without CMD/ADDR (30.5.8.3).
 *      - Byte order: byte 0 of the TX/RX array is on the wire first (30.5.8.2). ESP32-S3 is little-endian, so
 *        HWord/Word/DWord swap bytes to put the MSB first.
 *      - CPU-controlled transfer: 1..64 bytes through SPI_W0..W15 (30.3). Past 64 bytes the buffer wraps around
 *        and repeats bytes (30.5.5.1). Used by Byte/HWord/Word/DWord.
 *      - DMA-controlled single transfer: 1 B..32 KB (30.3). GDMA descriptors must be in internal RAM, and the
 *        configured DMA length should equal the real length (30.5.6.2). Used by Bytes.
 *      - Every transaction is wrapped in ZE_ESP_Mutex_LockTake / LockGive with cfg.lock_timeout_us.
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdint.h>

#include "driver/spi_master.h"
#include "esp_memory_utils.h"

#include "SPI.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define PRV_SPI_INLINE_MAX_BYTES (4U) /*!< Size of spi_transaction_t tx_data[] / rx_data[] */
#define PRV_SPI_BITS_PER_BYTE    (8U) /*!< spi_transaction_t lengths are in bits */
#define PRV_SPI_DMA_ALIGN_MASK   (3U) /*!< DMA buffer address must be word aligned (ESP32 TRM 2.3.2) */

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

/* PUBLIC VARIABLES **************************************************************************************************************
 ********************************************************************************************************************************/

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Check that DMA can use a buffer in place
 *  @details Internal RAM (not flash, not PSRAM) and a word aligned address. ESP-IDF would otherwise malloc a
 *           temporary buffer and copy on every call (spicommon_dma_setup_priv_buffer), which is slow and can fail.
 *  @param   p_buf Buffer to check
 *  @return  true if DMA capable and aligned */
static bool prv_is_dma_buf_ok(in void ro_ptr p_buf) {
    /* NULL is never a valid DMA buffer */
    if (IS_NULL(p_buf)) {
        /* Reject */
        return false;
    }

    /* Flash or PSRAM: DMA cannot reach it */
    if (!esp_ptr_dma_capable(p_buf)) {
        /* Reject */
        return false;
    }

    /* Internal RAM, usable in place only when word aligned */
    return (0U == ((uintptr_t)p_buf & PRV_SPI_DMA_ALIGN_MASK));
}

/** @brief   Run one half-duplex transaction: ADDR + DOUT (write) or ADDR + DIN (read), in one CS frame
 *  @details Exactly one of tx_len / rx_len is non-zero (ESP32 DMA rejects half-duplex MOSI + MISO, TRM 20.3.3).
 *           Up to 4 bytes go through trans.tx_data / rx_data (no buffer, no DMA rule). Longer data uses p_tx / p_rx
 *           directly: when the bus has DMA they must be DMA capable, else ESP-IDF copies them to a temporary buffer.
 *           The state is checked again after LockTake: ZE_SPI_Close may run while this task waits for the lock,
 *           and spi_device_*_transmit(NULL) would assert.
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value, right-aligned (ESP-IDF sends the low cfg.addr_bits bits, MSB first)
 *  @param   p_tx   Bytes to send in array order, NULL when tx_len = 0
 *  @param   tx_len DOUT length in bytes
 *  @param   p_rx   Received bytes in array order, NULL when rx_len = 0
 *  @param   rx_len DIN length in bytes
 *  @param   is_dma 0 = spi_device_polling_transmit (CPU busy-waits, short frames),
 *                  1 = spi_device_transmit (task sleeps until the SPI interrupt, long DMA frames)
 *  @retval  ZE_OK on success, ZE_ERR_INVALID_ARG, ZE_ERR_NOT_OPENED, ZE_ERR_INVALID_SIZE, ZE_ERR_NOT_SUPPORTED,
 *                 ZE_ERR_TIMEOUT (lock), or an ESP-IDF error (1:1) */
static ze_err_t prv_xfer(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in uint8_t ro_ptr p_tx, in ze_size_t tx_len,
                         out uint8_t rw_ptr p_rx, in ze_size_t rx_len, in uint8_t is_dma) {
    ze_err_t err = ZE_OK;
    esp_err_t esp_err = ESP_OK;
    spi_transaction_t trans = {0};
    ze_size_t byte_idx = 0U;

    /* Reject NULL control block */
    if (IS_NULL(p_ctrl)) {
        /* Nothing to transfer on */
        return ZE_ERR_INVALID_ARG;
    }

    /* No device handle before Open (fast check, repeated under the lock below) */
    if ((uint8_t)ZE_SPI_STATE_OPENED != p_ctrl->state) {
        /* Caller must Open first */
        return ZE_ERR_NOT_OPENED;
    }

    /* Half-duplex: exactly one data phase, never none and never both */
    if ((0U != tx_len) == (0U != rx_len)) {
        /* Both phases set, or no data at all */
        return ZE_ERR_INVALID_ARG;
    }

    /* The active phase needs its buffer */
    if (((0U != tx_len) && IS_NULL(p_tx)) || ((0U != rx_len) && IS_NULL(p_rx))) {
        /* Missing data buffer */
        return ZE_ERR_INVALID_ARG;
    }

    /* Longer than the bus was sized for in Open (max_transfer_sz) */
    if ((tx_len + rx_len) > p_ctrl->cfg.max_xfer_bytes) {
        /* ESP-IDF would reject it too, report it clearly */
        return ZE_ERR_INVALID_SIZE;
    }

    /* Interrupt + DMA path asked on a bus opened without DMA */
    if ((0U != is_dma) && (0U == p_ctrl->cfg.is_dma_en)) {
        /* Open with is_dma_en = 1 to use it */
        return ZE_ERR_NOT_SUPPORTED;
    }

    trans.addr = addr;                               /* W5500: (offset << 8) | control byte */
    trans.length = tx_len * PRV_SPI_BITS_PER_BYTE;   /* DOUT length in bits, 0 for a read */
    trans.rxlength = rx_len * PRV_SPI_BITS_PER_BYTE; /* DIN length in bits, 0 for a write */

    /* Short write: copy into the transaction itself */
    if ((0U != tx_len) && (tx_len <= PRV_SPI_INLINE_MAX_BYTES)) {
        trans.flags |= SPI_TRANS_USE_TXDATA;

        for (byte_idx = 0U; byte_idx < tx_len; byte_idx++) {
            trans.tx_data[byte_idx] = p_tx[byte_idx];
        }
    }
    /* Long write: send straight from the caller buffer */
    else if (0U != tx_len) {
        trans.tx_buffer = p_tx;
    }
    /* Short read: receive into the transaction itself, copied out after the transfer */
    else if (rx_len <= PRV_SPI_INLINE_MAX_BYTES) {
        trans.flags |= SPI_TRANS_USE_RXDATA;
    }
    /* Long read: receive straight into the caller buffer */
    else {
        trans.rx_buffer = p_rx;
    }

    err = ZE_ESP_Mutex_LockTake(&p_ctrl->lock, p_ctrl->cfg.lock_timeout_us);

    /* Another task holds the bus longer than the timeout */
    if (ZE_OK != err) {
        /* ZE_ERR_TIMEOUT, nothing was sent */
        return err;
    }

    /* ZE_SPI_Close may have run while this task waited for the lock */
    if ((uint8_t)ZE_SPI_STATE_OPENED != p_ctrl->state) {
        (void)ZE_ESP_Mutex_LockGive(&p_ctrl->lock);
        /* dev_handle is gone */
        return ZE_ERR_NOT_OPENED;
    }

    /* Long DMA frame: the task sleeps until the SPI interrupt, other tasks run meanwhile */
    if (0U != is_dma) {
        esp_err = spi_device_transmit(p_ctrl->dev_handle, &trans);
    }
    /* Short frame: busy-wait, cheaper than an interrupt round trip */
    else {
        esp_err = spi_device_polling_transmit(p_ctrl->dev_handle, &trans);
    }

    (void)ZE_ESP_Mutex_LockGive(&p_ctrl->lock);

    /* Short read succeeded: move rx_data to the caller */
    if ((ESP_OK == esp_err) && (0U != (trans.flags & SPI_TRANS_USE_RXDATA))) {
        for (byte_idx = 0U; byte_idx < rx_len; byte_idx++) {
            p_rx[byte_idx] = trans.rx_data[byte_idx];
        }
    }

    /* ze_err_t maps ESP-IDF codes 1:1 */
    return (ze_err_t)esp_err;
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

ze_err_t ZE_SPI_Open(inout ze_spi_ctrl_t rw_ptr p_ctrl, in ze_spi_cfg_t ro_ptr p_cfg) {
    esp_err_t esp_err = ESP_OK;

    /* Reject NULL arguments */
    if (IS_NULL(p_ctrl) || IS_NULL(p_cfg)) {
        /* Nothing to open */
        return ZE_ERR_INVALID_ARG;
    }

    /* Opening twice would leak the bus and the device handle */
    if ((uint8_t)ZE_SPI_STATE_CLOSED != p_ctrl->state) {
        /* Caller must Close first */
        return ZE_ERR_ALREADY_OPENED;
    }

    /* Address phase is at most 32 bits in GP-SPI master, SPI modes are 0..3 */
    if ((p_cfg->addr_bits > ZE_SPI_ADDR_BITS_MAX) || (p_cfg->mode > (uint8_t)ZE_SPI_MODE_3)) {
        /* Invalid configuration */
        return ZE_ERR_INVALID_ARG;
    }

    spi_bus_config_t bus_cfg = {
        .mosi_io_num     = p_cfg->pin_mosi,
        .miso_io_num     = p_cfg->pin_miso,
        .sclk_io_num     = p_cfg->pin_sclk,
        .quadwp_io_num   = ZE_SPI_PIN_NC,
        .quadhd_io_num   = ZE_SPI_PIN_NC,
        .max_transfer_sz = (int)p_cfg->max_xfer_bytes,
    };

    esp_err = spi_bus_initialize((spi_host_device_t)p_cfg->host_id, &bus_cfg,
                                 (0U != p_cfg->is_dma_en) ? SPI_DMA_CH_AUTO : SPI_DMA_DISABLED);

    /* Bus init failed: invalid pins, host already in use, or no free DMA channel */
    if (ESP_OK != esp_err) {
        return (ze_err_t)esp_err;
    }

    spi_device_interface_config_t dev_cfg = {
        .command_bits   = 0,
        .address_bits   = p_cfg->addr_bits,
        .dummy_bits     = 0,
        .mode           = p_cfg->mode,
        .clock_speed_hz = (int)p_cfg->clock_hz,
        .spics_io_num   = p_cfg->pin_cs,
        .queue_size     = 1,
        .flags          = SPI_DEVICE_HALFDUPLEX,
    };

    esp_err = spi_bus_add_device((spi_host_device_t)p_cfg->host_id, &dev_cfg, &p_ctrl->dev_handle);

    /* Device attach failed: release the bus so a later Open can retry */
    if (ESP_OK != esp_err) {
        (void)spi_bus_free((spi_host_device_t)p_cfg->host_id);
        /* Report the ESP-IDF error */
        return (ze_err_t)esp_err;
    }

    p_ctrl->cfg = *p_cfg;
    ZE_ATOMIC_CLR(&p_ctrl->lock);
    p_ctrl->state = (uint8_t)ZE_SPI_STATE_OPENED;

    /* Device ready for transfers */
    return ZE_OK;
}

ze_err_t ZE_SPI_Close(inout ze_spi_ctrl_t rw_ptr p_ctrl) {
    ze_err_t  err     = ZE_OK;
    esp_err_t esp_err = ESP_OK;

    /* Reject NULL control block */
    if (IS_NULL(p_ctrl)) {
        /* Nothing to close */
        return ZE_ERR_INVALID_ARG;
    }

    /* Closing a device that was never opened has no handle to free */
    if ((uint8_t)ZE_SPI_STATE_OPENED != p_ctrl->state) {
        /* Caller must Open first */
        return ZE_ERR_NOT_OPENED;
    }

    err = ZE_ESP_Mutex_LockTake(&p_ctrl->lock, p_ctrl->cfg.lock_timeout_us);

    /* Another task still holds the bus: do not pull the device away under it */
    if (ZE_OK != err) {
        /* ZE_ERR_TIMEOUT, caller may retry */
        return err;
    }

    esp_err = spi_bus_remove_device(p_ctrl->dev_handle);

    /* Device removal failed: keep the driver opened and usable */
    if (ESP_OK != esp_err) {
        (void)ZE_ESP_Mutex_LockGive(&p_ctrl->lock);
        /* Report the ESP-IDF error (1:1 mapping) */
        return (ze_err_t)esp_err;
    }

    p_ctrl->dev_handle = NULL;
    esp_err            = spi_bus_free((spi_host_device_t)p_ctrl->cfg.host_id);

    /* Device is gone either way, so the control block is closed even if the bus could not be freed */
    p_ctrl->state = (uint8_t)ZE_SPI_STATE_CLOSED;
    ZE_ATOMIC_CLR(&p_ctrl->lock);

    /* ESP_OK, or ESP_ERR_INVALID_STATE if another device still uses this host */
    return (ze_err_t)esp_err;
}

ze_err_t ZE_SPI_ByteWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in ze_byte_t val) {
    /* 1 byte fits trans.tx_data: CPU path, polling */
    return prv_xfer(p_ctrl, addr, &val, 1U, NULL, 0U, 0U);
}

ze_err_t ZE_SPI_ByteRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out ze_byte_t rw_ptr p_val) {
    /* 1 byte fits trans.rx_data: CPU path, polling. p_val == NULL is rejected by prv_xfer */
    return prv_xfer(p_ctrl, addr, NULL, 0U, p_val, 1U, 0U);
}

ze_err_t ZE_SPI_HWordWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in ze_hword_t val) {
    ze_byte_t buf[HWORD2BYTE] = {0};

    buf[0] = (ze_byte_t)(val.half >> 8U); /* MSB first on the wire */
    buf[1] = (ze_byte_t)(val.half);

    /* 2 bytes fit trans.tx_data: CPU path, polling */
    return prv_xfer(p_ctrl, addr, buf, HWORD2BYTE, NULL, 0U, 0U);
}

ze_err_t ZE_SPI_HWordRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out ze_hword_t rw_ptr p_val) {
    ze_err_t err = ZE_OK;
    ze_byte_t buf[HWORD2BYTE] = {0};

    /* Reject NULL output before touching the bus */
    if (IS_NULL(p_val)) {
        /* Nowhere to store the result */
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_xfer(p_ctrl, addr, NULL, 0U, buf, HWORD2BYTE, 0U);

    /* Rebuild only on success, buf is not valid otherwise */
    if (ZE_OK == err) {
        p_val->half = (uint16_t)(((uint16_t)buf[0] << 8U) | (uint16_t)buf[1]);
    }

    /* ZE_OK, or the prv_xfer error */
    return err;
}

ze_err_t ZE_SPI_WordWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in ze_word_t val) {
    ze_byte_t buf[WORD2BYTE] = {0};

    buf[0] = (ze_byte_t)(val.word >> 24U); /* MSB first on the wire */
    buf[1] = (ze_byte_t)(val.word >> 16U);
    buf[2] = (ze_byte_t)(val.word >> 8U);
    buf[3] = (ze_byte_t)(val.word);

    /* 4 bytes fit trans.tx_data exactly: CPU path, polling */
    return prv_xfer(p_ctrl, addr, buf, WORD2BYTE, NULL, 0U, 0U);
}

ze_err_t ZE_SPI_WordRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out ze_word_t rw_ptr p_val) {
    ze_err_t err = ZE_OK;
    ze_byte_t buf[WORD2BYTE] = {0};

    /* Reject NULL output before touching the bus */
    if (IS_NULL(p_val)) {
        /* Nowhere to store the result */
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_xfer(p_ctrl, addr, NULL, 0U, buf, WORD2BYTE, 0U);

    /* Rebuild only on success, buf is not valid otherwise */
    if (ZE_OK == err) {
        p_val->word = ((uint32_t)buf[0] << 24U) | ((uint32_t)buf[1] << 16U) | ((uint32_t)buf[2] << 8U) | (uint32_t)buf[3];
    }

    /* ZE_OK, or the prv_xfer error */
    return err;
}

ze_err_t ZE_SPI_DWordWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in ze_dword_t val) {
    ze_dword_t buf = {0}; /* union with uint64_t: 8-byte aligned, DMA can take .byte without a bounce copy */
    ze_size_t byte_idx = 0U;

    /* MSB first on the wire: byte 0 = bits 63..56 */
    for (byte_idx = 0U; byte_idx < DWORD2BYTE; byte_idx++) {
        buf.byte[byte_idx] = (ze_byte_t)(val.dword >> ((DWORD2BYTE - 1U - byte_idx) * PRV_SPI_BITS_PER_BYTE));
    }

    /* 8 bytes do not fit tx_data: tx_buffer on the stack (internal RAM), still a short polling frame */
    return prv_xfer(p_ctrl, addr, buf.byte, DWORD2BYTE, NULL, 0U, 0U);
}

ze_err_t ZE_SPI_DWordRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out ze_dword_t rw_ptr p_val) {
    ze_err_t err = ZE_OK;
    ze_dword_t buf = {0}; /* 8-byte aligned receive buffer, see DWordWrite */
    ze_size_t byte_idx = 0U;
    uint64_t dword = 0U;

    /* Reject NULL output before touching the bus */
    if (IS_NULL(p_val)) {
        /* Nowhere to store the result */
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_xfer(p_ctrl, addr, NULL, 0U, buf.byte, DWORD2BYTE, 0U);

    /* Rebuild only on success, buf is not valid otherwise */
    if (ZE_OK == err) {
        for (byte_idx = 0U; byte_idx < DWORD2BYTE; byte_idx++) {
            dword = (dword << PRV_SPI_BITS_PER_BYTE) | (uint64_t)buf.byte[byte_idx];
        }
        p_val->dword = dword;
    }

    /* ZE_OK, or the prv_xfer error */
    return err;
}

ze_err_t ZE_SPI_BytesWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in void ro_ptr p_src, in ze_size_t len) {
    /* DMA reads p_src directly: internal RAM and word aligned (ESP32 TRM 2.3.2), else ESP-IDF bounces each call */
    if (!prv_is_dma_buf_ok(p_src)) {
        /* Flash, PSRAM, NULL or unaligned buffer */
        return ZE_ERR_INVALID_ARG;
    }

    /* Array order, no byte swap. len, max_xfer_bytes and is_dma_en are checked by prv_xfer */
    return prv_xfer(p_ctrl, addr, (uint8_t const *)p_src, len, NULL, 0U, 1U);
}

ze_err_t ZE_SPI_BytesRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out void rw_ptr p_dst, in ze_size_t len) {
    /* DMA writes p_dst directly: same rules as BytesWrite */
    if (!prv_is_dma_buf_ok(p_dst)) {
        /* Flash, PSRAM, NULL or unaligned buffer */
        return ZE_ERR_INVALID_ARG;
    }

    /* Array order, no byte swap. len, max_xfer_bytes and is_dma_en are checked by prv_xfer */
    return prv_xfer(p_ctrl, addr, NULL, 0U, (uint8_t *)p_dst, len, 1U);
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/