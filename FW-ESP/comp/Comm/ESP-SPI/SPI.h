/********************************************************************************************************************************
 * @file SPI.h
 * @ingroup FW_ESP
 * @brief Header file for [[ESP-SPI]] master wrapper
 * @details
 *      One ze_spi_ctrl_t = one SPI device (one CS line) on one SPI host (GP-SPI2 for IO MUX pins).
 *      Half-duplex master: every call is one CS frame, ADDR (addr_bits) + DOUT for writes, ADDR + DIN for reads
 *      Multi-byte values (HWord/Word/DWord) are sent MSB first (big-endian, network order).
 *      Byte..DWord use CPU-controlled transfers (<= 64 bytes), Bytes uses DMA (up to 32 KB, needs is_dma_en).
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __ESP_SPI_SPI_H__
#define __ESP_SPI_SPI_H__

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdint.h>

#include "driver/spi_master.h"

#include "Common/Base/All.h"
#include "Common/Error/All.h"
#include "Comm/ESP-Mutex/All.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_HEADER

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef ZE_SPI_LOCK_TIMEOUT_US
    #define ZE_SPI_LOCK_TIMEOUT_US    (10000U)
#endif

#define ZE_SPI_ADDR_BITS_MAX      (32U) /*!< Width limit of the ESP-IDF address phase */
#define ZE_SPI_PIN_NC             (-1)  /*!< Pin not connected */

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief  SPI clock polarity / phase mode */
typedef enum e_ze_spi_mode {
    ZE_SPI_MODE_0 = 0, /*!< CPOL = 0, CPHA = 0 */
    ZE_SPI_MODE_1 = 1, /*!< CPOL = 0, CPHA = 1 */
    ZE_SPI_MODE_2 = 2, /*!< CPOL = 1, CPHA = 0 */
    ZE_SPI_MODE_3 = 3, /*!< CPOL = 1, CPHA = 1 */
} ze_spi_mode_t;

/** @brief  Driver state */
typedef enum e_ze_spi_state {
    ZE_SPI_STATE_CLOSED = 0,
    ZE_SPI_STATE_OPENED = 1,
} ze_spi_state_t;

/** @brief  Configuration passed to ZE_SPI_Open() */
typedef struct st_ze_spi_cfg {
    uint32_t clock_hz;       /*!< GP-SPI master up to 80 MHz; W5500 guarantees 33.3 MHz */
    uint32_t max_xfer_bytes; /*!< Largest Bytes transfer, <= 32 KB DMA single transfer; 64 B without DMA */
    uint32_t lock_timeout_us;
    int32_t  host_id;        /*!< spi_host_device_t, e.g. SPI2_HOST */
    int8_t   pin_sclk;
    int8_t   pin_mosi;
    int8_t   pin_miso;
    int8_t   pin_cs;         /*!< CS is driven by ESP-IDF (spics_io_num) */
    uint8_t  mode;           /*!< ze_spi_mode_t */
    uint8_t  addr_bits;      /*!< 0..ZE_SPI_ADDR_BITS_MAX, sent before the payload in the same CS frame */
    uint8_t  is_dma_en;
} ze_spi_cfg_t;

/** @brief  Runtime control block of one SPI device */
typedef struct st_ze_spi_ctrl {
    ze_spi_cfg_t        cfg;
    spi_device_handle_t dev_handle;
    ze_esp_mutex_t      lock;
    uint8_t             state; /*!< ze_spi_state_t */
} ze_spi_ctrl_t;

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Initialize the SPI bus and attach one device
 *  @param   p_ctrl Control block, must be in ZE_SPI_STATE_CLOSED
 *  @param   p_cfg  Configuration, copied into p_ctrl
 *  @retval  ZE_OK                 Device ready
 *  @retval  ZE_ERR_INVALID_ARG    NULL pointer or invalid configuration
 *  @retval  ZE_ERR_ALREADY_OPENED p_ctrl is already opened */
ze_err_t ZE_SPI_Open(inout ze_spi_ctrl_t rw_ptr p_ctrl, in ze_spi_cfg_t ro_ptr p_cfg);

/** @brief   Detach the device and free the SPI bus
 *  @param   p_ctrl Control block
 *  @retval  ZE_OK             Device closed
 *  @retval  ZE_ERR_NOT_OPENED p_ctrl is not opened */
ze_err_t ZE_SPI_Close(inout ze_spi_ctrl_t rw_ptr p_ctrl);

/** @brief   Write 1 byte after the address phase
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value (low cfg.addr_bits bits are sent)
 *  @param   val    Byte to send
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_ByteWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in ze_byte_t val);

/** @brief   Read 1 byte after the address phase
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value
 *  @param   p_val  Received byte
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_ByteRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out ze_byte_t rw_ptr p_val);

/** @brief   Write 2 bytes, MSB first
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value
 *  @param   val    Half-word to send
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_HWordWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in ze_hword_t val);

/** @brief   Read 2 bytes, MSB first
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value
 *  @param   p_val  Received half-word
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_HWordRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out ze_hword_t rw_ptr p_val);

/** @brief   Write 4 bytes, MSB first
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value
 *  @param   val    Word to send
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_WordWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in ze_word_t val);

/** @brief   Read 4 bytes, MSB first
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value
 *  @param   p_val  Received word
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_WordRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out ze_word_t rw_ptr p_val);

/** @brief   Write 8 bytes, MSB first
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value
 *  @param   val    Double-word to send
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_DWordWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in ze_dword_t val);

/** @brief   Read 8 bytes, MSB first
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value
 *  @param   p_val  Received double-word
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_DWordRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out ze_dword_t rw_ptr p_val);

/** @brief   Write a byte array with DMA, in array order
 *  @note    p_src must be DMA capable (internal RAM, MALLOC_CAP_DMA) and 4-byte aligned, else ZE_ERR_INVALID_ARG.
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value
 *  @param   p_src  Bytes to send
 *  @param   len    Number of bytes, 1..cfg.max_xfer_bytes
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_BytesWrite(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, in void ro_ptr p_src, in ze_size_t len);

/** @brief   Read a byte array with DMA, in array order
 *  @note    p_dst must be DMA capable (internal RAM, MALLOC_CAP_DMA) and 4-byte aligned, else ZE_ERR_INVALID_ARG.
 *  @param   p_ctrl Control block
 *  @param   addr   Address phase value
 *  @param   p_dst  Received bytes
 *  @param   len    Number of bytes, 1..cfg.max_xfer_bytes
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_SPI_BytesRead(inout ze_spi_ctrl_t rw_ptr p_ctrl, in uint32_t addr, out void rw_ptr p_dst, in ze_size_t len);

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_FOOTER

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __ESP_SPI_SPI_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/