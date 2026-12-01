/********************************************************************************************************************************
 * @file Eth_W5500.c
 * @ingroup ZonalECU_FWv2
 * @brief Low-level W5500 Ethernet controller driver implementation over bare-metal ESP-SPI (CPU FIFO + GDMA)
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdbool.h>
#include <stdint.h>

#include "esp_rom_sys.h"

#include "Eth_W5500.h"
#include "Comm/ESP-GPIO/GPIO.h"
#include "Comm/ESP-Logger/SysLog.h"
#include "Comm/ESP-Mem/Mem.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef ZE_W5500_DEBUG_LOG_EN
    #define ZE_W5500_DEBUG_LOG_EN     (0U)                             /*!< Enable verbose read-after-write SPI diagnostic logs */
#endif

#define ZE_W5500_MAGIC_OPEN       CHART2UINT32('W', '5', '5', '0') /*!< Magic key marking an initialized W5500 instance */
#define ZE_W5500_FIXED_BUF_BYTES  (8U)                             /*!< Stack buffer capacity for 1/2/4-byte register ops */
#define ZE_W5500_SW_RESET_POLLS   (100U)                           /*!< Max 1 ms polls while waiting for MR.RST clear */
#define ZE_W5500_CMD_POLLS        (1000U)                          /*!< Max 10 us polls while waiting for Sn_CR clear */
#define ZE_W5500_PTR_STABLE_TRIES (5U)                             /*!< Max retries to read stable Sn_RX_WR pointer */
#define ZE_W5500_STEP_DELAY_1MS   (1000U)                          /*!< 1 ms delay increment in microseconds */
#define ZE_W5500_STEP_DELAY_10US  (10U)                            /*!< 10 us delay increment in microseconds */

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief Default W5500 configuration using board pin definitions from FW-Config.h */
static ze_w5500_conf_t s_ze_w5500_default_conf = {
    .spi_conf = {
        .host         = ZE_SPI_HOST_SPI2,
        .mode.uint8 = ZE_SPI_MODE_0,
        .pin = {
            .sclk = (sint8_t)PIN_W5500_SCLK,
            .mosi = (sint8_t)PIN_W5500_MOSI,
            .miso = (sint8_t)PIN_W5500_MISO,
            .cs   = (sint8_t)PIN_W5500_SCS,
        },
        .dma          = {.mode = ZE_SPI_DMA_AUTO, .n_bytes = ZE_W5500_FRAME_BUF_BYTES},
        .queue_depth  = ZE_SPI_QUEUE_DEPTH_3,
        .sclk_freq_hz = ZE_SPI_SCLK_FREQ_20M_HZ,
    },
    .spi_timeout_ms  = ZE_W5500_DEFAULT_TIMEOUT_MS,
    .lock_timeout_us = ZE_W5500_DEFAULT_LOCK_US,
    .pin_rst         = (sint8_t)PIN_W5500_RST,
    .pin_int         = (sint8_t)PIN_W5500_INT,
};

/* PUBLIC VARIABLES **************************************************************************************************************
 ********************************************************************************************************************************/

ze_w5500_conf_t *gp_ze_w5500_config = &s_ze_w5500_default_conf;
ze_w5500_instance_t g_ze_w5500_ctrl = {0};

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Validate that a W5500 instance pointer is non-NULL, opened, and bound to a config
 *  @param   p_ctrl Pointer to W5500 instance control block
 *  @return  true if valid and open, false otherwise */
static inline bool prv_w5500_is_open(ro ze_w5500_instance_t ro_ptr p_ctrl) {
    /* Verify instance pointer, magic key, and active config pointer */
    if (IS_NULL(p_ctrl) || (ZE_W5500_MAGIC_OPEN != p_ctrl->open) || IS_NULL(p_ctrl->p_conf)) {
        /* Reject uninitialized or invalid control block */
        return false;
    }

    /* Instance is properly initialized */
    return true;
}

/** @brief   Encode the 3-byte W5500 SPI frame header using explicit bit masks and shifts
 *  @param   p_hdr    Destination 3-byte header buffer
 *  @param   reg_addr 16-bit offset address (transmitted Big-Endian)
 *  @param   bsb      5-bit Block Select Bits
 *  @param   rw_dir   Read/Write direction bit
 *  @param   op_mode  2-bit SPI Operation Mode (VDM / FDM1 / FDM2 / FDM4) */
static inline void prv_w5500_build_header(out uint8_t rw_ptr p_hdr, in uint16_t reg_addr, in ze_w5500_bsb_t bsb,
                                          in ze_w5500_rw_t rw_dir, in ze_w5500_om_t op_mode) {
    uint32_t ctrl_byte = ((((uint32_t)bsb) & ZE_W5500_CTRL_BSB_MASK) << ZE_W5500_CTRL_BSB_SHIFT) |
                         ((((uint32_t)rw_dir) & ZE_W5500_CTRL_RW_MASK) << ZE_W5500_CTRL_RW_SHIFT) |
                         (((uint32_t)op_mode) & ZE_W5500_CTRL_OM_MASK);

    p_hdr[0] = (uint8_t)((reg_addr >> 8U) & 0xFFU);
    p_hdr[1] = (uint8_t)(reg_addr & 0xFFU);
    p_hdr[2] = (uint8_t)(ctrl_byte & 0xFFU);
}

/** @brief   Resolve effective SPI transaction timeout in milliseconds
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @return  Configured timeout_ms or ZE_W5500_DEFAULT_TIMEOUT_MS if zero */
static inline uint32_t prv_w5500_timeout_ms(ro ze_w5500_instance_t ro_ptr p_ctrl) {
    /* Fall back to default timeout when configuration leaves it as zero */
    if (0U == p_ctrl->p_conf->spi_timeout_ms) {
        /* Return standard default timeout */
        return ZE_W5500_DEFAULT_TIMEOUT_MS;
    }

    /* Return caller-configured SPI timeout */
    return p_ctrl->p_conf->spi_timeout_ms;
}

/** @brief   Acquire the per-instance W5500 bus mutex
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @return  ZE_SUCCESS on lock acquired, or error code */
static inline ze_err_t prv_w5500_lock(inout ze_w5500_instance_t rw_ptr p_ctrl) {
    uint32_t lock_us = (0U == p_ctrl->p_conf->lock_timeout_us) ? ZE_W5500_DEFAULT_LOCK_US : p_ctrl->p_conf->lock_timeout_us;

    /* Take per-instance atomic/hybrid mutex */
    return ZE_ESP_Mutex_LockTake(&p_ctrl->lock, lock_us);
}

/** @brief   Release the per-instance W5500 bus mutex
 *  @param   p_ctrl Pointer to initialized W5500 instance control block */
static inline void prv_w5500_unlock(inout ze_w5500_instance_t rw_ptr p_ctrl) {
    (void)ZE_ESP_Mutex_LockGive(&p_ctrl->lock);
}

/** @brief   Configure W5500 RST and INT control GPIOs through the ESP-GPIO driver
 *  @param   p_conf Pointer to W5500 configuration structure
 *  @return  ZE_SUCCESS on success, or error code */
static ze_err_t prv_w5500_config_gpios(ro ze_w5500_conf_t ro_ptr p_conf) {
    ze_gpio_t w5500_gpio = {
        .valid = g_ze_gpio.valid,
        .conf  = {{0}},
    };
    bool has_gpio = false;

    /* Configure RST pin as active-low push-pull output, initially de-asserted (HIGH) */
    if (p_conf->pin_rst >= 0) {
        /* Reject out-of-range RST pin number */
        if ((uint32_t)p_conf->pin_rst >= ZE_GPIO_NUM_MAX) {
            /* Return invalid argument for unsupported pin index */
            return ZE_ERR_INVALID_ARG;
        }
        w5500_gpio.conf[p_conf->pin_rst].mode = ZE_OUTPUT_PUSH_PULL;
        w5500_gpio.conf[p_conf->pin_rst].pull = ZE_PULL_NONE;
        w5500_gpio.conf[p_conf->pin_rst].level = ZE_STAT_HIGH;
        has_gpio = true;
    }

    /* Configure INT pin as active-low falling-edge input with internal pull-up */
    if (p_conf->pin_int >= 0) {
        /* Reject out-of-range INT pin number */
        if ((uint32_t)p_conf->pin_int >= ZE_GPIO_NUM_MAX) {
            /* Return invalid argument for unsupported pin index */
            return ZE_ERR_INVALID_ARG;
        }
        w5500_gpio.conf[p_conf->pin_int].mode = ZE_EXT_NEG_EDGE_TRIG;
        w5500_gpio.conf[p_conf->pin_int].pull = ZE_PULL_UP;
        w5500_gpio.conf[p_conf->pin_int].level = ZE_STAT_DISABLED;
        has_gpio = true;
    }

    /* Apply hardware configuration only when at least one control pin is assigned */
    if (has_gpio) {
        /* Delegate pad configuration to ESP-GPIO driver */
        return ZE_GPIO_Enable(&w5500_gpio);
    }

    /* No discrete control GPIOs configured */
    return ZE_SUCCESS;
}

/** @brief   Execute a fixed-length (1, 2, or 4 bytes) SPI register read on the CPU FIFO fast path
 *  @param   p_ctrl    Pointer to initialized W5500 instance control block
 *  @param   bsb       5-bit Block Select Bits
 *  @param   reg_addr  16-bit register offset address
 *  @param   op_mode   Fixed data length operation mode (FDM1 / FDM2 / FDM4)
 *  @param   len_bytes Number of payload bytes to read (1, 2, or 4)
 *  @param   p_out     Destination buffer for raw Big-Endian payload bytes
 *  @return  ZE_SUCCESS on success, or error code */
static ze_err_t prv_w5500_reg_read_fixed(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                                         in ze_w5500_om_t op_mode, in uint8_t len_bytes, out uint8_t rw_ptr p_out) {
    uint8_t tx_local[ZE_W5500_FIXED_BUF_BYTES] = {0};
    uint8_t rx_local[ZE_W5500_FIXED_BUF_BYTES] = {0};
    ze_err_t err = ZE_SUCCESS;

    /* Acquire bus lock before starting SPI transaction */
    err = prv_w5500_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        /* Propagate lock timeout or error */
        return err;
    }

   prv_w5500_build_header(tx_local, reg_addr, bsb, ZE_W5500_RW_READ, op_mode);

    ze_spi_trans_t trans = {
        .p_tx_data  = tx_local,
        .p_rx_data  = rx_local,
        .length     = ZE_W5500_HEADER_BYTES + (uint32_t)len_bytes,
        .timeout_ms = prv_w5500_timeout_ms(p_ctrl),
    };

    /* Transfer 4..7 bytes through ESP-SPI CPU FIFO fast path */
    err = ZE_SPI_TxRxD(&p_ctrl->spi_ctrl, &trans);
   prv_w5500_unlock(p_ctrl);

    /* Propagate SPI failure without modifying output buffer */
    if (ZE_SUCCESS != err) {
        /* Return underlying SPI error */
        return err;
    }

    /* Copy received payload bytes past the 3-byte SPI header */
    for (uint8_t idx = 0U; idx < len_bytes; ++idx) {
        p_out[idx] = rx_local[ZE_W5500_HEADER_BYTES + idx];
    }

    /* Fixed-length register read succeeded */
    return ZE_SUCCESS;
}

/** @brief   Execute a fixed-length (1, 2, or 4 bytes) SPI register write on the CPU FIFO fast path
 *  @param   p_ctrl    Pointer to initialized W5500 instance control block
 *  @param   bsb       5-bit Block Select Bits
 *  @param   reg_addr  16-bit register offset address
 *  @param   op_mode   Fixed data length operation mode (FDM1 / FDM2 / FDM4)
 *  @param   len_bytes Number of payload bytes to write (1, 2, or 4)
 *  @param   p_in      Source buffer containing raw Big-Endian payload bytes
 *  @return  ZE_SUCCESS on success, or error code */
static ze_err_t prv_w5500_reg_write_fixed(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                                          in ze_w5500_om_t op_mode, in uint8_t len_bytes, ro uint8_t ro_ptr p_in) {
    uint8_t tx_local[ZE_W5500_FIXED_BUF_BYTES] = {0};
    ze_err_t err = ZE_SUCCESS;

    /* Acquire bus lock before starting SPI transaction */
    err = prv_w5500_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        /* Propagate lock timeout or error */
        return err;
    }

   prv_w5500_build_header(tx_local, reg_addr, bsb, ZE_W5500_RW_WRITE, op_mode);

    for (uint8_t idx = 0U; idx < len_bytes; ++idx) {
        tx_local[ZE_W5500_HEADER_BYTES + idx] = p_in[idx];
    }

    ze_spi_trans_t trans = {
        .p_tx_data  = tx_local,
        .p_rx_data  = NULL,
        .length     = ZE_W5500_HEADER_BYTES + (uint32_t)len_bytes,
        .timeout_ms = prv_w5500_timeout_ms(p_ctrl),
    };

    /* Transfer 4..7 bytes TX-only through ESP-SPI CPU FIFO fast path */
    err = ZE_SPI_TxD(&p_ctrl->spi_ctrl, &trans);
   prv_w5500_unlock(p_ctrl);

    /* Return SPI transmit result */
    return err;
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Initialize W5500 control block, GPIO control pins (RST/INT), and underlying bare-metal SPI bus
 *  @param   p_ctrl Pointer to statically allocated W5500 instance control block
 *  @param   p_conf Pointer to read-only W5500 configuration structure
 *  @retval  ZE_SUCCESS            Controller initialized and SPI bus opened
 *  @retval  ZE_ERR_INVALID_ARG    p_ctrl or p_conf is NULL, or SPI mode is not Mode 0/3
 *  @retval  ZE_ERR_ALREADY_OPENED Instance is already open */
ze_err_t ZE_W5500_Open(inout ze_w5500_instance_t rw_ptr p_ctrl, ro ze_w5500_conf_t ro_ptr p_conf) {
    ze_err_t err = ZE_SUCCESS;

    /* Validate input pointers */
    if (IS_NULL(p_ctrl) || IS_NULL(p_conf)) {
        /* Reject NULL arguments */
        return ZE_ERR_INVALID_ARG;
    }

    /* Prevent double initialization of an active instance */
    if (ZE_W5500_MAGIC_OPEN == p_ctrl->open) {
        /* Reject already-opened control block */
        return ZE_ERR_ALREADY_OPENED;
    }

    /* W5500 hardware strictly supports SPI Mode 0 and Mode 3 */
    if ((ZE_SPI_MODE_0 != p_conf->spi_conf.mode.code) && (ZE_SPI_MODE_3 != p_conf->spi_conf.mode.code)) {
        /* Reject unsupported SPI clock polarity/phase */
        return ZE_ERR_INVALID_ARG;
    }

    /* Zero-initialize the static control block and DMA buffers */
    err = ZE_MemSet(p_ctrl, 0U, (uint32_t)sizeof(ze_w5500_instance_t));
    if (ZE_SUCCESS != err) {
        /* Return memory clear failure */
        return err;
    }

    /* Configure discrete RST and INT GPIO pins */
    err = prv_w5500_config_gpios(p_conf);
    if (ZE_SUCCESS != err) {
        /* Return GPIO configuration failure */
        return err;
    }

    /* Open underlying bare-metal SPI controller with GDMA support */
    err = ZE_SPI_Open(&p_ctrl->spi_ctrl, &p_conf->spi_conf);
    if (ZE_SUCCESS != err) {
        /* Return SPI initialization failure */
        return err;
    }

    /* Initialize per-instance mutex in unlocked state */
    (void)ZE_ESP_Mutex_LockGive(&p_ctrl->lock);

    p_ctrl->p_conf = p_conf;
    p_ctrl->p_callback = NULL;
    p_ctrl->p_context = NULL;
    p_ctrl->open = ZE_W5500_MAGIC_OPEN;

    /* Controller is ready for bare-metal or RTOS register access */
    return ZE_SUCCESS;
}

/** @brief   Close W5500 controller instance and release the underlying SPI bus
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @retval  ZE_SUCCESS         Controller closed cleanly
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open */
ze_err_t ZE_W5500_Close(inout ze_w5500_instance_t rw_ptr p_ctrl) {
    ze_err_t err = ZE_SUCCESS;

    /* Ensure instance is open before tearing down hardware */
    if (!prv_w5500_is_open(p_ctrl)) {
        /* Reject invalid or closed instance */
        return ZE_ERR_INVALID_ARG;
    }

    /* Close underlying bare-metal SPI controller */
    err = ZE_SPI_Close(&p_ctrl->spi_ctrl);

    /* Reset control block state even if SPI close reported an error */
    (void)ZE_ESP_Mutex_LockGive(&p_ctrl->lock);
    p_ctrl->open = 0U;
    p_ctrl->p_conf = NULL;
    p_ctrl->p_callback = NULL;
    p_ctrl->p_context = NULL;

    /* Return SPI close status */
    return err;
}

/** @brief   Perform hardware reset via the RST pin and wait for W5500 internal PLL lock
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @retval  ZE_SUCCESS           Hardware reset completed
 *  @retval  ZE_ERR_INVALID_ARG   p_ctrl is NULL or not open
 *  @retval  ZE_ERR_NOT_SUPPORTED RST pin is not configured (pin_rst < 0) */
ze_err_t ZE_W5500_HwReset(inout ze_w5500_instance_t rw_ptr p_ctrl) {
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance state */
    if (!prv_w5500_is_open(p_ctrl)) {
        /* Reject uninitialized instance */
        return ZE_ERR_INVALID_ARG;
    }

    /* Verify RST pin is assigned */
    if (p_ctrl->p_conf->pin_rst < 0) {
        /* Cannot perform hardware reset without RST GPIO */
        return ZE_ERR_NOT_SUPPORTED;
    }

    /* Hold bus lock so no SPI transaction occurs while chip is in reset */
    err = prv_w5500_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        /* Return mutex timeout or error */
        return err;
    }

    /* Assert active-low RST pulse (>= 500 us per W5500 datasheet) */
    err = ZE_GPIO_PinSet((uint32_t)p_ctrl->p_conf->pin_rst, ZE_STAT_LOW);
    if (ZE_SUCCESS == err) {
       esp_rom_delay_us(ZE_W5500_RESET_HOLD_US);
        err = ZE_GPIO_PinSet((uint32_t)p_ctrl->p_conf->pin_rst, ZE_STAT_HIGH);
    }

    /* Wait for W5500 internal PLL to stabilize in 1 ms steps */
    if (ZE_SUCCESS == err) {
        for (uint32_t ms = 0U; ms < ZE_W5500_PLL_LOCK_WAIT_MS; ++ms) {
           esp_rom_delay_us(ZE_W5500_STEP_DELAY_1MS);
        }
    }

   prv_w5500_unlock(p_ctrl);

    /* Return reset operation result */
    return err;
}

/** @brief   Trigger W5500 software reset via MR[7] and wait until hardware clears the reset bit
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @retval  ZE_SUCCESS         Software reset completed
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open
 *  @retval  ZE_ERR_TIMEOUT     Hardware did not clear MR.RST within poll limit */
ze_err_t ZE_W5500_SwReset(inout ze_w5500_instance_t rw_ptr p_ctrl) {
    ze_err_t err = ZE_SUCCESS;
    uint8_t mr_val = 0U;

    /* Validate instance state */
    if (!prv_w5500_is_open(p_ctrl)) {
        /* Reject uninitialized instance */
        return ZE_ERR_INVALID_ARG;
    }

    /* Assert software reset bit in Common Mode Register (MR) */
    err = ZE_W5500_RegWrite8(p_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_MR, (uint8_t)ZE_W5500_MR_RST);
    if (ZE_SUCCESS != err) {
        /* Propagate SPI write error */
        return err;
    }

    /* Poll MR until hardware auto-clears the RST bit */
    for (uint32_t poll_cnt = 0U; poll_cnt < ZE_W5500_SW_RESET_POLLS; ++poll_cnt) {
       esp_rom_delay_us(ZE_W5500_STEP_DELAY_1MS);

        err = ZE_W5500_RegRead8(p_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_MR, &mr_val);
        if (ZE_SUCCESS != err) {
            /* Propagate SPI read error */
            return err;
        }

        /* Check whether hardware cleared MR[7] */
        if (0U == (mr_val & (uint8_t)ZE_W5500_MR_RST)) {
            /* Software reset completed */
            return ZE_SUCCESS;
        }
    }

    /* W5500 did not finish software reset within timeout */
    return ZE_ERR_TIMEOUT;
}

/** @brief   Read W5500 silicon chip version from VERSIONR (0x0039, expected value 0x04)
 *  @param   p_ctrl    Pointer to initialized W5500 instance control block
 *  @param   p_version Pointer to receive the 8-bit chip version code
 *  @retval  ZE_SUCCESS         Version read successfully
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl or p_version is NULL, or instance not open */
ze_err_t ZE_W5500_VersionGet(inout ze_w5500_instance_t rw_ptr p_ctrl, out uint8_t rw_ptr p_version) {
    /* Validate instance and output pointer */
    if (!prv_w5500_is_open(p_ctrl) || IS_NULL(p_version)) {
        /* Reject invalid arguments */
        return ZE_ERR_INVALID_ARG;
    }

    /* Read single-byte VERSIONR register from Common block */
    return ZE_W5500_RegRead8(p_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_VERSIONR, p_version);
}

/** @brief   Check whether the W5500 active-low INT pin is currently asserted
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_is_active Pointer to receive interrupt assertion state (true when INT pin is LOW)
 *  @retval  ZE_SUCCESS           Pin state read successfully
 *  @retval  ZE_ERR_INVALID_ARG   p_ctrl or p_is_active is NULL, or instance not open
 *  @retval  ZE_ERR_NOT_SUPPORTED INT pin is not configured (pin_int < 0) */
ze_err_t ZE_W5500_IsIntActive(ro ze_w5500_instance_t ro_ptr p_ctrl, out bool rw_ptr p_is_active) {
    uint32_t pin_level = 0U;

    /* Validate instance and output pointer */
    if (!prv_w5500_is_open(p_ctrl) || IS_NULL(p_is_active)) {
        /* Reject invalid arguments */
        return ZE_ERR_INVALID_ARG;
    }

    /* Verify INT pin is configured */
    if (p_ctrl->p_conf->pin_int < 0) {
        /* Cannot poll interrupt pin when unassigned */
        return ZE_ERR_NOT_SUPPORTED;
    }

    /* Read physical logic level directly from GPIO input register */
    pin_level = ZE_GPIO_LevelQuickGet((uint32_t)p_ctrl->p_conf->pin_int);
    if (ZE_GPIO_QUICK_GET_ERR == pin_level) {
        /* Reject invalid hardware pin index */
        return ZE_ERR_INVALID_ARG;
    }

    /* W5500 asserts INT by pulling the line LOW */
    *p_is_active = (0U == pin_level);

    /* Interrupt status read successfully */
    return ZE_SUCCESS;
}

/** @brief   Register an optional user callback and context for W5500 interrupt notifications
 *  @param   p_ctrl     Pointer to initialized W5500 instance control block
 *  @param   p_callback Callback function pointer (NULL to unregister)
 *  @param   p_context  User context pointer forwarded to callback
 *  @retval  ZE_SUCCESS         Callback updated
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open */
ze_err_t ZE_W5500_CallbackSet(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_callback_t p_callback,
                              rw void rw_ptr p_context) {
    /* Validate instance state */
    if (!prv_w5500_is_open(p_ctrl)) {
        /* Reject uninitialized instance */
        return ZE_ERR_INVALID_ARG;
    }

    p_ctrl->p_callback = p_callback;
    p_ctrl->p_context = p_context;

    /* Callback hook updated */
    return ZE_SUCCESS;
}

/** @brief   Read an 8-bit register value using 1-byte Fixed Data Length Mode (CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   p_val    Pointer to receive the 8-bit register value
 *  @retval  ZE_SUCCESS         Register read completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegRead8(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                           out uint8_t rw_ptr p_val) {
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance and output pointer */
    if (!prv_w5500_is_open(p_ctrl) || IS_NULL(p_val)) {
        /* Reject invalid arguments */
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_w5500_reg_read_fixed(p_ctrl, bsb, reg_addr, ZE_W5500_OM_FDM1, 1U, p_val);

    #if (1U == ZE_W5500_DEBUG_LOG_EN)
        if (ZE_SUCCESS == err) {
           ZE_LOGI("W5500 R8  [BSB=0x%02X Addr=0x%04X] = 0x%02X", (unsigned)bsb, (unsigned)reg_addr, (unsigned)(*p_val));
        }
    #endif

    /* Return fixed 8-bit read status */
    return err;
}

/** @brief   Write an 8-bit register value using 1-byte Fixed Data Length Mode (CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   val      8-bit value to write
 *  @retval  ZE_SUCCESS         Register write completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegWrite8(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                            in uint8_t val) {
    uint8_t raw_byte = val;
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance state */
    if (!prv_w5500_is_open(p_ctrl)) {
        /* Reject uninitialized instance */
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_w5500_reg_write_fixed(p_ctrl, bsb, reg_addr, ZE_W5500_OM_FDM1, 1U, &raw_byte);

    #if (1U == ZE_W5500_DEBUG_LOG_EN)
        if (ZE_SUCCESS == err) {
           ZE_LOGI("W5500 W8  [BSB=0x%02X Addr=0x%04X] = 0x%02X", (unsigned)bsb, (unsigned)reg_addr, (unsigned)val);
        }
    #endif

    /* Return fixed 8-bit write status */
    return err;
}

/** @brief   Read a 16-bit Big-Endian register value into host byte order (FDM2, CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   p_val    Pointer to receive the 16-bit host-order value
 *  @retval  ZE_SUCCESS         Register read completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegRead16(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                            out uint16_t rw_ptr p_val) {
    uint8_t raw[HWORD2BYTE] = {0};
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance and output pointer */
    if (!prv_w5500_is_open(p_ctrl) || IS_NULL(p_val)) {
        /* Reject invalid arguments */
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_w5500_reg_read_fixed(p_ctrl, bsb, reg_addr, ZE_W5500_OM_FDM2, (uint8_t)HWORD2BYTE, raw);
    if (ZE_SUCCESS != err) {
        /* Propagate SPI or lock error */
        return err;
    }

    /* Assemble Big-Endian wire bytes into 16-bit host integer */
    *p_val = (uint16_t)(((uint16_t)raw[0] << 8U) | (uint16_t)raw[1]);

    #if (1U == ZE_W5500_DEBUG_LOG_EN)
       ZE_LOGI("W5500 R16 [BSB=0x%02X Addr=0x%04X] = 0x%04X", (unsigned)bsb, (unsigned)reg_addr, (unsigned)(*p_val));
    #endif

    /* 16-bit register read completed */
    return ZE_SUCCESS;
}

/** @brief   Write a 16-bit host-order value in Big-Endian format (FDM2, CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   val      16-bit host-order value to write
 *  @retval  ZE_SUCCESS         Register write completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegWrite16(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                             in uint16_t val) {
    uint8_t raw[HWORD2BYTE] = {0};
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance state */
    if (!prv_w5500_is_open(p_ctrl)) {
        /* Reject uninitialized instance */
        return ZE_ERR_INVALID_ARG;
    }

    /* Convert host-order 16-bit value into Big-Endian wire format */
    raw[0] = (uint8_t)((val >> 8U) & 0xFFU);
    raw[1] = (uint8_t)(val & 0xFFU);

    err = prv_w5500_reg_write_fixed(p_ctrl, bsb, reg_addr, ZE_W5500_OM_FDM2, (uint8_t)HWORD2BYTE, raw);

    #if (1U == ZE_W5500_DEBUG_LOG_EN)
        if (ZE_SUCCESS == err) {
           ZE_LOGI("W5500 W16 [BSB=0x%02X Addr=0x%04X] = 0x%04X", (unsigned)bsb, (unsigned)reg_addr, (unsigned)val);
        }
    #endif

    /* Return 16-bit register write status */
    return err;
}

/** @brief   Read a 32-bit Big-Endian register value into host byte order (FDM4, CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   p_val    Pointer to receive the 32-bit host-order value
 *  @retval  ZE_SUCCESS         Register read completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegRead32(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                            out uint32_t rw_ptr p_val) {
    uint8_t raw[WORD2BYTE] = {0};
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance and output pointer */
    if (!prv_w5500_is_open(p_ctrl) || IS_NULL(p_val)) {
        /* Reject invalid arguments */
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_w5500_reg_read_fixed(p_ctrl, bsb, reg_addr, ZE_W5500_OM_FDM4, (uint8_t)WORD2BYTE, raw);
    if (ZE_SUCCESS != err) {
        /* Propagate SPI or lock error */
        return err;
    }

    /* Assemble Big-Endian wire bytes into 32-bit host integer */
    *p_val = ((uint32_t)raw[0] << 24U) | ((uint32_t)raw[1] << 16U) | ((uint32_t)raw[2] << 8U) | (uint32_t)raw[3];

    #if (1U == ZE_W5500_DEBUG_LOG_EN)
       ZE_LOGI("W5500 R32 [BSB=0x%02X Addr=0x%04X] = 0x%08lX", (unsigned)bsb, (unsigned)reg_addr, (unsigned long)(*p_val));
    #endif

    /* 32-bit register read completed */
    return ZE_SUCCESS;
}

/** @brief   Write a 32-bit host-order value in Big-Endian format (FDM4, CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   val      32-bit host-order value to write
 *  @retval  ZE_SUCCESS         Register write completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegWrite32(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                             in uint32_t val) {
    uint8_t raw[WORD2BYTE] = {0};
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance state */
    if (!prv_w5500_is_open(p_ctrl)) {
        /* Reject uninitialized instance */
        return ZE_ERR_INVALID_ARG;
    }

    /* Convert host-order 32-bit value into Big-Endian wire format */
    raw[0] = (uint8_t)((val >> 24U) & 0xFFU);
    raw[1] = (uint8_t)((val >> 16U) & 0xFFU);
    raw[2] = (uint8_t)((val >> 8U) & 0xFFU);
    raw[3] = (uint8_t)(val & 0xFFU);

    err = prv_w5500_reg_write_fixed(p_ctrl, bsb, reg_addr, ZE_W5500_OM_FDM4, (uint8_t)WORD2BYTE, raw);

    #if (1U == ZE_W5500_DEBUG_LOG_EN)
        if (ZE_SUCCESS == err) {
           ZE_LOGI("W5500 W32 [BSB=0x%02X Addr=0x%04X] = 0x%08lX", (unsigned)bsb, (unsigned)reg_addr, (unsigned long)val);
        }
    #endif

    /* Return 32-bit register write status */
    return err;
}

/** @brief   Read a burst of bytes from W5500 using Variable Data Length Mode (automatic GDMA > 61B)
 *  @param   p_ctrl    Pointer to initialized W5500 instance control block
 *  @param   bsb       5-bit Block Select Bits (Common, Socket Register, or Socket RX Buffer)
 *  @param   reg_addr  16-bit starting offset address
 *  @param   p_buf     Destination buffer to store received bytes
 *  @param   len_bytes Number of payload bytes to read (1 to ZE_W5500_MAX_PAYLOAD_BYTES)
 *  @retval  ZE_SUCCESS          Burst read completed
 *  @retval  ZE_ERR_INVALID_ARG  Null pointer or instance not open
 *  @retval  ZE_ERR_INVALID_SIZE len_bytes is 0 or exceeds ZE_W5500_MAX_PAYLOAD_BYTES
 *  @retval  ZE_ERR_TIMEOUT      Bus mutex or SPI transfer timed out */
ze_err_t ZE_W5500_RegReadBuf(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                             out uint8_t rw_ptr p_buf, in uint16_t len_bytes) {
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance and output buffer pointer */
    if (!prv_w5500_is_open(p_ctrl) || IS_NULL(p_buf)) {
        /* Reject invalid arguments */
        return ZE_ERR_INVALID_ARG;
    }

    /* Validate burst payload length bounds */
    if ((0U == len_bytes) || (len_bytes > ZE_W5500_MAX_PAYLOAD_BYTES)) {
        /* Reject zero or oversized payload length */
        return ZE_ERR_INVALID_SIZE;
    }

    /* Acquire per-instance bus mutex before modifying shared DRAM frame buffers */
    err = prv_w5500_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        /* Propagate mutex timeout or error */
        return err;
    }

   prv_w5500_build_header(p_ctrl->tx_buf.byte, reg_addr, bsb, ZE_W5500_RW_READ, ZE_W5500_OM_VDM);

    /* Zero-fill TX payload bytes so MOSI clocks clean zeros during read phase */
    (void)ZE_MemSet(&p_ctrl->tx_buf.byte[ZE_W5500_HEADER_BYTES], 0U, (uint32_t)len_bytes);

    ze_spi_trans_t trans = {
        .p_tx_data  = p_ctrl->tx_buf.byte,
        .p_rx_data  = p_ctrl->rx_buf.byte,
        .length     = ZE_W5500_HEADER_BYTES + (uint32_t)len_bytes,
        .timeout_ms = prv_w5500_timeout_ms(p_ctrl),
    };

    /* Execute continuous full-duplex SPI burst (auto-routes to GDMA when length > 64B) */
    err = ZE_SPI_TxRxD(&p_ctrl->spi_ctrl, &trans);
    if (ZE_SUCCESS == err) {
        err = ZE_MemCopy(p_buf, &p_ctrl->rx_buf.byte[ZE_W5500_HEADER_BYTES], (uint32_t)len_bytes);
    }

   prv_w5500_unlock(p_ctrl);

    /* Return burst read result */
    return err;
}

/** @brief   Write a burst of bytes to W5500 using Variable Data Length Mode (automatic GDMA > 61B)
 *  @param   p_ctrl    Pointer to initialized W5500 instance control block
 *  @param   bsb       5-bit Block Select Bits (Common, Socket Register, or Socket TX Buffer)
 *  @param   reg_addr  16-bit starting offset address
 *  @param   p_data    Source buffer containing bytes to write
 *  @param   len_bytes Number of payload bytes to write (1 to ZE_W5500_MAX_PAYLOAD_BYTES)
 *  @retval  ZE_SUCCESS          Burst write completed
 *  @retval  ZE_ERR_INVALID_ARG  Null pointer or instance not open
 *  @retval  ZE_ERR_INVALID_SIZE len_bytes is 0 or exceeds ZE_W5500_MAX_PAYLOAD_BYTES
 *  @retval  ZE_ERR_TIMEOUT      Bus mutex or SPI transfer timed out */
ze_err_t ZE_W5500_RegWriteBuf(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                              ro uint8_t ro_ptr p_data, in uint16_t len_bytes) {
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance and source buffer pointer */
    if (!prv_w5500_is_open(p_ctrl) || IS_NULL(p_data)) {
        /* Reject invalid arguments */
        return ZE_ERR_INVALID_ARG;
    }

    /* Validate burst payload length bounds */
    if ((0U == len_bytes) || (len_bytes > ZE_W5500_MAX_PAYLOAD_BYTES)) {
        /* Reject zero or oversized payload length */
        return ZE_ERR_INVALID_SIZE;
    }

    /* Acquire per-instance bus mutex before staging DRAM TX buffer */
    err = prv_w5500_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        /* Propagate mutex timeout or error */
        return err;
    }

   prv_w5500_build_header(p_ctrl->tx_buf.byte, reg_addr, bsb, ZE_W5500_RW_WRITE, ZE_W5500_OM_VDM);

    /* Stage caller payload right after the 3-byte SPI header in word-aligned DRAM */
    err = ZE_MemCopy(&p_ctrl->tx_buf.byte[ZE_W5500_HEADER_BYTES], p_data, (uint32_t)len_bytes);
    if (ZE_SUCCESS == err) {
        ze_spi_trans_t trans = {
            .p_tx_data  = p_ctrl->tx_buf.byte,
            .p_rx_data  = NULL,
            .length     = ZE_W5500_HEADER_BYTES + (uint32_t)len_bytes,
            .timeout_ms = prv_w5500_timeout_ms(p_ctrl),
        };

        /* Execute continuous TX-only SPI burst (auto-routes to GDMA when length > 64B) */
        err = ZE_SPI_TxD(&p_ctrl->spi_ctrl, &trans);
    }

   prv_w5500_unlock(p_ctrl);

    /* Return burst write result */
    return err;
}

/** @brief   Flush all unread data in a socket RX buffer by syncing Sn_RX_RD to Sn_RX_WR and issuing RECV
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   sock_num Target hardware socket index (0..7)
 *  @retval  ZE_SUCCESS         Socket RX buffer flushed cleanly
 *  @retval  ZE_ERR_INVALID_ARG Invalid instance or sock_num >= 8
 *  @retval  ZE_ERR_TIMEOUT     Hardware command completion timed out */
ze_err_t ZE_W5500_SocketRxClear(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num) {
    ze_w5500_bsb_t sock_bsb = ZE_W5500_BSB_S0_REG;
    ze_err_t err = ZE_SUCCESS;
    uint16_t rx_wr_1 = 0U;
    uint16_t rx_wr_2 = 0U;
    uint8_t cmd_val = 0U;

    /* Validate instance and socket index bounds */
    if (!prv_w5500_is_open(p_ctrl) || (sock_num >= ZE_W5500_SOCKET_COUNT)) {
        /* Reject invalid instance or out-of-range socket index */
        return ZE_ERR_INVALID_ARG;
    }

    sock_bsb = ZE_W5500_BsbSocketReg(sock_num);

    /* Read Sn_RX_WR twice until stable (hardware may update asynchronously on incoming packets) */
    for (uint32_t attempt = 0U; attempt < ZE_W5500_PTR_STABLE_TRIES; ++attempt) {
        err = ZE_W5500_RegRead16(p_ctrl, sock_bsb, ZE_W5500_SN_RX_WR0, &rx_wr_1);
        if (ZE_SUCCESS != err) {
            /* Propagate SPI read error */
            return err;
        }

        err = ZE_W5500_RegRead16(p_ctrl, sock_bsb, ZE_W5500_SN_RX_WR0, &rx_wr_2);
        if (ZE_SUCCESS != err) {
            /* Propagate SPI read error */
            return err;
        }

        /* Stop retrying once two consecutive pointer reads agree */
        if (rx_wr_1 == rx_wr_2) {
            /* Stable RX write pointer obtained */
            break;
        }
    }

    /* Advance Sn_RX_RD to match Sn_RX_WR, discarding all queued RX bytes without SPI clocks */
    err = ZE_W5500_RegWrite16(p_ctrl, sock_bsb, ZE_W5500_SN_RX_RD0, rx_wr_2);
    if (ZE_SUCCESS != err) {
        /* Propagate pointer write error */
        return err;
    }

    /* Issue RECV command so W5500 commits the updated RX read pointer */
    err = ZE_W5500_RegWrite8(p_ctrl, sock_bsb, ZE_W5500_SN_CR, (uint8_t)ZE_W5500_SN_CR_RECV);
    if (ZE_SUCCESS != err) {
        /* Propagate command write error */
        return err;
    }

    /* Wait until W5500 clears Sn_CR to indicate command acceptance */
    for (uint32_t poll_cnt = 0U; poll_cnt < ZE_W5500_CMD_POLLS; ++poll_cnt) {
        err = ZE_W5500_RegRead8(p_ctrl, sock_bsb, ZE_W5500_SN_CR, &cmd_val);
        if (ZE_SUCCESS != err) {
            /* Propagate status read error */
            return err;
        }

        /* Command register returns 0x00 once accepted */
        if ((uint8_t)ZE_W5500_SN_CR_NONE == cmd_val) {
            /* Socket RX buffer successfully cleared */
            return ZE_SUCCESS;
        }

       esp_rom_delay_us(ZE_W5500_STEP_DELAY_10US);
    }

    /* W5500 command register failed to clear before timeout */
    return ZE_ERR_TIMEOUT;
}

/** @brief   Execute a 5-byte SPI loopback diagnostic frame (3B VERSIONR read header + 2B test bytes)
 *  @param   p_ctrl     Pointer to initialized W5500 instance control block
 *  @param   p_tx_data  Pointer to 2-byte test payload to transmit
 *  @param   p_rx_frame Pointer to 5-byte output buffer capturing raw MISO response
 *  @retval  ZE_SUCCESS         Diagnostic transaction completed
 *  @retval  ZE_ERR_INVALID_ARG Null pointer or instance not open
 *  @retval  ZE_ERR_TIMEOUT     SPI transaction timed out */
ze_err_t ZE_W5500_LoopbackTest(inout ze_w5500_instance_t rw_ptr p_ctrl, ro uint8_t ro_ptr p_tx_data,
                               out uint8_t rw_ptr p_rx_frame) {
    uint8_t tx_frame[ZE_W5500_LOOPBACK_RX_BYTES] = {0};
    ze_err_t err = ZE_SUCCESS;

    /* Validate instance and diagnostic buffer pointers */
    if (!prv_w5500_is_open(p_ctrl) || IS_NULL(p_tx_data) || IS_NULL(p_rx_frame)) {
        /* Reject invalid arguments */
        return ZE_ERR_INVALID_ARG;
    }

    /* Acquire bus lock before starting diagnostic SPI transfer */
    err = prv_w5500_lock(p_ctrl);
    if (ZE_SUCCESS != err) {
        /* Propagate mutex timeout or error */
        return err;
    }

   prv_w5500_build_header(tx_frame, ZE_W5500_REG_VERSIONR, ZE_W5500_BSB_COMMON_REG, ZE_W5500_RW_READ, ZE_W5500_OM_FDM2);
    tx_frame[3] = p_tx_data[0];
    tx_frame[4] = p_tx_data[1];

    ze_spi_trans_t trans = {
        .p_tx_data  = tx_frame,
        .p_rx_data  = p_rx_frame,
        .length     = ZE_W5500_LOOPBACK_RX_BYTES,
        .timeout_ms = prv_w5500_timeout_ms(p_ctrl),
    };

    /* Execute single continuous 5-byte SPI frame */
    err = ZE_SPI_TxRxD(&p_ctrl->spi_ctrl, &trans);
   prv_w5500_unlock(p_ctrl);

    /* Log raw 5-byte SPI echo when transaction succeeds */
    if (ZE_SUCCESS == err) {
       ZE_LOGI("[W5500 Loopback] RX: %02X %02X %02X %02X %02X", (unsigned)p_rx_frame[0], (unsigned)p_rx_frame[1],
                (unsigned)p_rx_frame[2], (unsigned)p_rx_frame[3], (unsigned)p_rx_frame[4]);
    }

    /* Return diagnostic transfer result */
    return err;
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/