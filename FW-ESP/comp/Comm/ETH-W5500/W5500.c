/********************************************************************************************************************************
 * @file W5500.c
 * @ingroup W5500
 * @brief Source file for [[ETH-W5500]] driver
 * @details
 *      Reference: W5500 Datasheet Version 1.1.0 (chapters 2, 4, 5). Register rules are summarized in W5500_Regs.h.
 *      Register access = one half-duplex ESP-SPI frame: addr = ZE_W5500_SPI_ADDR(offset, bsb, rwb), then the
 *      payload MSB first. VDM mode (OM = 00): CS framing gives the length, so any payload size works.
 *      Socket buffer pointers (Sn_TX_WR, Sn_RX_RD) are 16-bit offsets: the W5500 maps them into the socket buffer and
 *      wraps around by itself, so one VDM frame can cross the end of the buffer, and a 16-bit add overflow is fine.
 *      Waits: busy-wait in PRV_W5500_POLL_STEP_US steps for the first ZE_W5500_CMD_TIMEOUT_US (commands finish in
 *      microseconds), then one RTOS tick per poll (SEND can wait for ARP, up to ZE_W5500_SEND_TIMEOUT_US).
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdint.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "Comm/ESP-GPIO/All.h"
#include "Comm/ESP-SPI/All.h"
#include "W5500.h"
#include "W5500_Regs.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define PRV_W5500_SPI_CLK_MAX_HZ (33300000U) /*!< Highest guaranteed SCLK (Datasheet 5.5) */
#define PRV_W5500_POLL_STEP_US   (10U)       /*!< Busy-wait step while polling a register */
#define PRV_W5500_BUF_KB_MAX     (16U)       /*!< Largest single socket buffer */
#define PRV_W5500_KB_TO_BYTE     (1024U)
#define PRV_W5500_TICK_US        (1000000U / (uint32_t)configTICK_RATE_HZ) /*!< One vTaskDelay(1) in us */
#define PRV_W5500_STABLE_TRY_MAX (4U)        /*!< Tries to get 2 equal reads of Sn_TX_FSR / Sn_RX_RSR */
#define PRV_W5500_MCAST_MAC0     (0x01U)     /*!< Multicast MAC = 01:00:5E + low 23 bits of the group IP (RFC 1112) */
#define PRV_W5500_MCAST_MAC1     (0x00U)
#define PRV_W5500_MCAST_MAC2     (0x5EU)
#define PRV_W5500_MCAST_IP1_MSK  (0x7FU)     /*!< Bit 23 of the group IP is not mapped */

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

/** @brief   Write one 8-bit register
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   bsb    ZE_W5500_BSB_COMMON or ZE_W5500_BSB_SOCK()
 *  @param   offset Register offset
 *  @param   val    Value
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_reg8_write(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t bsb, in uint16_t offset, in uint8_t val) {
    /* One frame: offset, control byte, 1 data byte */
    return ZE_SPI_ByteWrite(&p_ctrl->spi, ZE_W5500_SPI_ADDR(offset, bsb, ZE_W5500_CTRL_RWB_WRITE), val);
}

/** @brief   Read one 8-bit register
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   bsb    ZE_W5500_BSB_COMMON or ZE_W5500_BSB_SOCK()
 *  @param   offset Register offset
 *  @param   p_val  Value read
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_reg8_read(inout ze_w5500_ctrl_t rw_ptr p_ctrl,                                                               \
                              in    uint8_t                bsb,                                                                  \
                              in    uint16_t               offset,                                                               \
                              out   uint8_t         rw_ptr p_val) {
    /* One frame: offset, control byte, 1 data byte back */
    return ZE_SPI_ByteRead(&p_ctrl->spi, ZE_W5500_SPI_ADDR(offset, bsb, ZE_W5500_CTRL_RWB_READ), p_val);
}

/** @brief   Write one 16-bit register, MSB at the lower offset
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   bsb    ZE_W5500_BSB_COMMON or ZE_W5500_BSB_SOCK()
 *  @param   offset Offset of the MSB
 *  @param   val    Value in host order
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_reg16_write(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t bsb, in uint16_t offset, in uint16_t val) {
    ze_hword_t hword = {
        .half = val,
    };

    /* ZE_SPI_HWordWrite sends the MSB first */
    return ZE_SPI_HWordWrite(&p_ctrl->spi, ZE_W5500_SPI_ADDR(offset, bsb, ZE_W5500_CTRL_RWB_WRITE), hword);
}

/** @brief   Read one 16-bit register, MSB at the lower offset
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   bsb    ZE_W5500_BSB_COMMON or ZE_W5500_BSB_SOCK()
 *  @param   offset Offset of the MSB
 *  @param   p_val  Value in host order
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_reg16_read(inout ze_w5500_ctrl_t rw_ptr p_ctrl,                                                              \
                               in    uint8_t                bsb,                                                                 \
                               in    uint16_t               offset,                                                              \
                               out   uint16_t        rw_ptr p_val) {
    ze_hword_t hword = {0};
    ze_err_t err = ZE_SPI_HWordRead(&p_ctrl->spi, ZE_W5500_SPI_ADDR(offset, bsb, ZE_W5500_CTRL_RWB_READ), &hword);

    /* ZE_SPI_HWordRead rebuilt the MSB-first bytes, copy only on success */
    if (ZE_OK == err) {
        *p_val = hword.half;
    }

    /* Result */
    return err;
}

/** @brief   Write 4 bytes in network order (SIPR, GAR, SUBR, SHAR, Sn_DIPR)
 *  @details CPU path (ZE_SPI_WordWrite), so p_bytes may live in flash, e.g. a const cfg.
 *  @param   p_ctrl  Control block (SPI opened)
 *  @param   bsb     ZE_W5500_BSB_COMMON or ZE_W5500_BSB_SOCK()
 *  @param   offset  Offset of p_bytes[0]
 *  @param   p_bytes 4 bytes, p_bytes[0] first on the wire
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_reg32_bytes_write(inout ze_w5500_ctrl_t rw_ptr p_ctrl,                                                       \
                                      in    uint8_t                bsb,                                                          \
                                      in    uint16_t               offset,                                                       \
                                      in    uint8_t         ro_ptr p_bytes) {
    ze_word_t word = {
        .word = ((uint32_t)p_bytes[0] << 24U) | ((uint32_t)p_bytes[1] << 16U) | ((uint32_t)p_bytes[2] << 8U) | (uint32_t)p_bytes[3],
    };

    /* ZE_SPI_WordWrite sends the MSB (p_bytes[0]) first */
    return ZE_SPI_WordWrite(&p_ctrl->spi, ZE_W5500_SPI_ADDR(offset, bsb, ZE_W5500_CTRL_RWB_WRITE), word);
}

/** @brief   Read 4 bytes in network order (SIPR, GAR, SUBR, SHAR)
 *  @param   p_ctrl  Control block (SPI opened)
 *  @param   bsb     ZE_W5500_BSB_COMMON or ZE_W5500_BSB_SOCK()
 *  @param   offset  Offset of p_bytes[0]
 *  @param   p_bytes 4 bytes, p_bytes[0] = first byte on the wire
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_reg32_bytes_read(inout ze_w5500_ctrl_t rw_ptr p_ctrl,                                                        \
                                     in    uint8_t                bsb,                                                           \
                                     in    uint16_t               offset,                                                        \
                                     out   uint8_t         rw_ptr p_bytes) {
    ze_word_t word = {0};
    ze_err_t err = ZE_SPI_WordRead(&p_ctrl->spi, ZE_W5500_SPI_ADDR(offset, bsb, ZE_W5500_CTRL_RWB_READ), &word);

    /* MSB = first byte on the wire = p_bytes[0], unpack only on success */
    if (ZE_OK == err) {
        p_bytes[0] = (uint8_t)(word.word >> 24U);
        p_bytes[1] = (uint8_t)(word.word >> 16U);
        p_bytes[2] = (uint8_t)(word.word >> 8U);
        p_bytes[3] = (uint8_t)word.word;
    }

    /* Result */
    return err;
}

/** @brief   Write the 6-byte MAC to SHAR: 4 bytes at SHAR, then 2 bytes at SHAR + 4
 *  @details No 6-byte CPU-path SPI call, and DWordWrite would overwrite 2 bytes of SIPR.
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   p_mac  6 bytes, network order
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_mac_write(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t ro_ptr p_mac) {
    uint16_t mac_tail = (uint16_t)(((uint16_t)p_mac[4] << 8U) | (uint16_t)p_mac[5]);
    ze_err_t err = prv_reg32_bytes_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_SHAR, &p_mac[0]);

    /* Continue with the MAC tail only if the head was written */
    if (ZE_OK == err) {
        err = prv_reg16_write(p_ctrl, ZE_W5500_BSB_COMMON, (uint16_t)(ZE_W5500_REG_SHAR + 4U), mac_tail);
    }

    /* First error, or ZE_OK */
    return err;
}

/** @brief   Wait one poll step
 *  @details Busy-wait while the wait is short (commands finish in microseconds), then sleep one tick so other tasks
 *           run during long waits (SEND waiting for ARP).
 *  @param   waited_us Time already waited
 *  @return  New waited time */
static uint32_t prv_poll_wait(in uint32_t waited_us) {
    /* Short wait: busy-wait one step */
    if (waited_us < ZE_W5500_CMD_TIMEOUT_US) {
        esp_rom_delay_us(PRV_W5500_POLL_STEP_US);
        /* One step more */
        return waited_us + PRV_W5500_POLL_STEP_US;
    }

    vTaskDelay(1);

    /* One tick more */
    return waited_us + PRV_W5500_TICK_US;
}

/** @brief   Poll an 8-bit register until it equals a value
 *  @param   p_ctrl     Control block (SPI opened)
 *  @param   bsb        ZE_W5500_BSB_COMMON or ZE_W5500_BSB_SOCK()
 *  @param   offset     Register offset
 *  @param   expected   Value to wait for
 *  @param   timeout_us Upper bound of the wait
 *  @retval  ZE_OK when the value matched, ZE_ERR_TIMEOUT, or ESP-SPI error code */
static ze_err_t prv_reg8_wait(inout ze_w5500_ctrl_t rw_ptr p_ctrl,                                                               \
                              in    uint8_t                bsb,                                                                  \
                              in    uint16_t               offset,                                                               \
                              in    uint8_t                expected,                                                             \
                              in    uint32_t               timeout_us) {
    uint8_t val = 0U;
    uint32_t waited_us = 0U;
    ze_err_t err = prv_reg8_read(p_ctrl, bsb, offset, &val);

    /* Poll until the value matches, the bound is reached, or SPI fails */
    while ((ZE_OK == err) && (expected != val) && (waited_us < timeout_us)) {
        waited_us = prv_poll_wait(waited_us);
        err = prv_reg8_read(p_ctrl, bsb, offset, &val);
    }

    /* SPI failed */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Matched, or still different after the bound */
    return (expected == val) ? ZE_OK : ZE_ERR_TIMEOUT;
}

/** @brief   Read Sn_TX_FSR or Sn_RX_RSR: read twice until both values match
 *  @details The W5500 may update the 16-bit value between its 2 bytes, so a single read can mix an old MSB with a
 *           new LSB (Datasheet Sn_TX_FSR / Sn_RX_RSR note).
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   bsb    Socket register block
 *  @param   offset ZE_W5500_SN_TX_FSR or ZE_W5500_SN_RX_RSR
 *  @param   p_val  Stable value
 *  @retval  ZE_OK on success, ZE_ERR_TIMEOUT (never stable), or ESP-SPI error code */
static ze_err_t prv_reg16_read_stable(inout ze_w5500_ctrl_t rw_ptr p_ctrl,                                                       \
                                      in    uint8_t                bsb,                                                          \
                                      in    uint16_t               offset,                                                       \
                                      out   uint16_t        rw_ptr p_val) {
    ze_err_t err = ZE_OK;
    uint16_t first = 0U;
    uint16_t second = 0U;

    for (uint8_t try_idx = 0U; try_idx < PRV_W5500_STABLE_TRY_MAX; ++try_idx) {
        err = prv_reg16_read(p_ctrl, bsb, offset, &first);

        /* Second read only if the first one worked */
        if (ZE_OK == err) {
            err = prv_reg16_read(p_ctrl, bsb, offset, &second);
        }

        /* SPI failed */
        if (ZE_OK != err) {
            /* Report */
            return err;
        }

        /* Same value twice: not caught in the middle of an update */
        if (first == second) {
            *p_val = first;
            /* Stable */
            return ZE_OK;
        }
    }

    /* Kept changing */
    return ZE_ERR_TIMEOUT;
}

/** @brief   Block Select value of the register block of one socket
 *  @param   sock_idx Socket index 0..ZE_W5500_SOCK_NUM-1
 *  @return  BSB value */
static uint8_t prv_sock_bsb(in uint8_t sock_idx) {
    /* (n << 2) + 1 */
    return ZE_W5500_BSB_SOCK(sock_idx, ZE_W5500_BLK_SOCK_REG);
}

/** @brief   Check one socket buffer size
 *  @param   size_kb Size in KB
 *  @return  true for 0, 1, 2, 4, 8 or 16 (0 or a power of 2, at most 16) */
static bool prv_is_buf_kb_valid(in uint8_t size_kb) {
    /* A power of 2 has a single bit set, so size_kb & (size_kb - 1) clears it; 0 passes too */
    return (size_kb <= PRV_W5500_BUF_KB_MAX) && (0U == (size_kb & (uint8_t)(size_kb - 1U)));
}

/** @brief   Check every socket buffer size and the TX / RX totals
 *  @param   p_cfg Configuration
 *  @return  true if every size is valid and both sums are <= ZE_W5500_BUF_TOTAL_KB */
static bool prv_is_buf_cfg_valid(in ze_w5500_cfg_t ro_ptr p_cfg) {
    uint32_t tx_sum_kb = 0U;
    uint32_t rx_sum_kb = 0U;

    for (uint8_t sock_idx = 0U; sock_idx < ZE_W5500_SOCK_NUM; ++sock_idx) {

        /* One invalid size is enough to reject the whole configuration */
        if (!prv_is_buf_kb_valid(p_cfg->sock_tx_kb[sock_idx]) || !prv_is_buf_kb_valid(p_cfg->sock_rx_kb[sock_idx])) {
            /* Reject */
            return false;
        }

        tx_sum_kb += p_cfg->sock_tx_kb[sock_idx];
        rx_sum_kb += p_cfg->sock_rx_kb[sock_idx];
    }

    /* TX and RX memories are 16 KB each, assigned from socket 0 upward */
    return (tx_sum_kb <= ZE_W5500_BUF_TOTAL_KB) && (rx_sum_kb <= ZE_W5500_BUF_TOTAL_KB);
}

/** @brief   A socket is usable when it has a TX or an RX buffer
 *  @param   p_cfg    Configuration
 *  @param   sock_idx Socket index 0..ZE_W5500_SOCK_NUM-1
 *  @return  true if usable */
static bool prv_is_sock_buf_set(in ze_w5500_cfg_t ro_ptr p_cfg, in uint8_t sock_idx) {
    /* 0 KB on both sides: the socket has no memory */
    return (0U != p_cfg->sock_tx_kb[sock_idx]) || (0U != p_cfg->sock_rx_kb[sock_idx]);
}

/** @brief   Common entry check of the public APIs
 *  @param   p_ctrl Control block
 *  @retval  ZE_OK if opened, ZE_ERR_INVALID_ARG (NULL) or ZE_ERR_NOT_OPENED */
static ze_err_t prv_open_check(in ze_w5500_ctrl_t ro_ptr p_ctrl) {
    /* No control block */
    if (IS_NULL(p_ctrl)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    /* SPI and p_cfg exist only between Open and Close */
    return ((uint8_t)ZE_W5500_STATE_OPENED == p_ctrl->state) ? ZE_OK : ZE_ERR_NOT_OPENED;
}

/** @brief   Entry check of the socket APIs: driver opened, index in range, socket has a buffer
 *  @param   p_ctrl   Control block
 *  @param   sock_idx Socket index
 *  @retval  ZE_OK, ZE_ERR_INVALID_ARG, ZE_ERR_NOT_OPENED or ZE_W5500_ERR_SOCK */
static ze_err_t prv_sock_check(in ze_w5500_ctrl_t ro_ptr p_ctrl, in uint8_t sock_idx) {
    ze_err_t err = prv_open_check(p_ctrl);

    /* Driver not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Index >= 8 would wrap into another block (prv_sock_bsb), 0 KB sockets have no memory */
    return ((sock_idx < ZE_W5500_SOCK_NUM) && prv_is_sock_buf_set(p_ctrl->p_cfg, sock_idx)) ? ZE_OK : ZE_W5500_ERR_SOCK;
}

/** @brief   Run one socket command: wait Sn_CR == 0, write Sn_CR, wait Sn_CR == 0 again
 *  @details Sn_CR back to 0x00 only means "accepted" (Datasheet Sn_CR): the result shows in Sn_SR / Sn_IR.
 *           A command written while Sn_CR != 0x00 would be lost, hence the first wait.
 *  @param   p_ctrl   Control block (SPI opened)
 *  @param   sock_idx Socket index (checked)
 *  @param   cmd      ze_w5500_sn_cr_t
 *  @retval  ZE_OK on success, ZE_ERR_TIMEOUT, or ESP-SPI error code */
static ze_err_t prv_sock_cmd(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, in uint8_t cmd) {
    uint8_t bsb = prv_sock_bsb(sock_idx);
    ze_err_t err = prv_reg8_wait(p_ctrl, bsb, ZE_W5500_SN_CR, 0x00U, ZE_W5500_CMD_TIMEOUT_US);

    /* Previous command accepted: send the new one */
    if (ZE_OK == err) {
        err = prv_reg8_write(p_ctrl, bsb, ZE_W5500_SN_CR, cmd);
    }

    /* Wait until the chip took it */
    if (ZE_OK == err) {
        err = prv_reg8_wait(p_ctrl, bsb, ZE_W5500_SN_CR, 0x00U, ZE_W5500_CMD_TIMEOUT_US);
    }

    /* First error, or ZE_OK */
    return err;
}

/** @brief   Close one socket if it is not closed yet, then drop its old Sn_IR flags
 *  @param   p_ctrl   Control block (SPI opened)
 *  @param   sock_idx Socket index (checked)
 *  @retval  ZE_OK on success, ZE_ERR_TIMEOUT (Sn_SR never became SOCK_CLOSED), or ESP-SPI error code */
static ze_err_t prv_sock_close(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx) {
    uint8_t bsb = prv_sock_bsb(sock_idx);
    uint8_t status = (uint8_t)ZE_W5500_SOCK_CLOSED;
    ze_err_t err = prv_reg8_read(p_ctrl, bsb, ZE_W5500_SN_SR, &status);

    /* Already closed: no command needed */
    if ((ZE_OK == err) && ((uint8_t)ZE_W5500_SOCK_CLOSED != status)) {
        err = prv_sock_cmd(p_ctrl, sock_idx, (uint8_t)ZE_W5500_SN_CR_CLOSE);

        /* Accepted is not done: wait for the state */
        if (ZE_OK == err) {
            err = prv_reg8_wait(p_ctrl, bsb, ZE_W5500_SN_SR, (uint8_t)ZE_W5500_SOCK_CLOSED, ZE_W5500_CMD_TIMEOUT_US);
        }
    }

    /* Old events must not show up on the next OPEN (write 1 to clear) */
    if (ZE_OK == err) {
        err = prv_reg8_write(p_ctrl, bsb, ZE_W5500_SN_IR, ZE_W5500_SN_IR_ALL);
    }

    /* First error, or ZE_OK */
    return err;
}

/** @brief   Keep the first error of a sequence that must run to the end (Close)
 *  @param   first_err Error kept so far
 *  @param   step_err  Error of the last step
 *  @return  first_err if it is already an error, else step_err */
static ze_err_t prv_first_err(in ze_err_t first_err, in ze_err_t step_err) {
    /* An earlier error wins */
    return (ZE_OK != first_err) ? first_err : step_err;
}

/** @brief   Check a configuration before touching the hardware
 *  @param   p_cfg Configuration
 *  @retval  ZE_OK                 Valid
 *  @retval  ZE_ERR_INVALID_ARG    SPI frame / mode / clock or pin invalid
 *  @retval  ZE_W5500_ERR_BUF_SIZE Socket buffer sizes invalid */
static ze_err_t prv_cfg_check(in ze_w5500_cfg_t ro_ptr p_cfg) {

    /* W5500 frame = 16-bit offset + 8-bit control byte, SPI mode 0 or 3 only (Datasheet 2.1, 2.2) */
    if ((ZE_W5500_SPI_ADDR_BITS != p_cfg->spi.addr_bits) ||
        (((uint8_t)ZE_SPI_MODE_0 != p_cfg->spi.mode) && ((uint8_t)ZE_SPI_MODE_3 != p_cfg->spi.mode))) {
        /* Wrong SPI frame */
        return ZE_ERR_INVALID_ARG;
    }

    /* SCLK above 33.3 MHz is not guaranteed (Datasheet 5.5) */
    if ((0U == p_cfg->spi.clock_hz) || (p_cfg->spi.clock_hz > PRV_W5500_SPI_CLK_MAX_HZ)) {
        /* Clock out of range */
        return ZE_ERR_INVALID_ARG;
    }

    /* Pins index the ze_gpio_t conf[] array: NC or 0..ZE_GPIO_NUM_MAX-1 */
    if ((p_cfg->pin_rst < ZE_SPI_PIN_NC) || (p_cfg->pin_rst >= ZE_GPIO_NUM_MAX) || (p_cfg->pin_int < ZE_SPI_PIN_NC) ||
        (p_cfg->pin_int >= ZE_GPIO_NUM_MAX)) {
        /* Pin out of range */
        return ZE_ERR_INVALID_ARG;
    }

    /* A callback needs the INTn pin */
    if (IS_NOT_NULL(p_cfg->irq_cb) && (ZE_SPI_PIN_NC == p_cfg->pin_int)) {
        /* Contradictory configuration */
        return ZE_ERR_INVALID_ARG;
    }

    /* Socket buffer sizes and totals */
    if (!prv_is_buf_cfg_valid(p_cfg)) {
        /* Sizes not in {0, 1, 2, 4, 8, 16} or sum > 16 KB */
        return ZE_W5500_ERR_BUF_SIZE;
    }

    /* Configuration usable */
    return ZE_OK;
}

/** @brief   Configure RSTn (output, HIGH) and INTn (input, pull-up), only these 2 pins
 *  @details ZE_GPIO_Enable() skips pins left at ZE_GPIO_DISABLED, so a zeroed ze_gpio_t touches nothing else.
 *           Never pass this struct to ZE_GPIO_Disable(): it would disable every other pin.
 *  @param   p_cfg Configuration
 *  @retval  ZE_OK on success, or ESP-GPIO error code */
static ze_err_t prv_gpio_setup(in ze_w5500_cfg_t ro_ptr p_cfg) {
    ze_gpio_t gpio = {0};
    ze_err_t err = ZE_OK;

    /* RSTn: push-pull output, chip out of reset */
    if (ZE_SPI_PIN_NC != p_cfg->pin_rst) {
        gpio.conf[p_cfg->pin_rst].mode = ZE_OUTPUT_PUSH_PULL;
        gpio.conf[p_cfg->pin_rst].pull = ZE_PULL_NONE;
    }

    /* INTn: open-drain active low on the W5500 side, so a pull-up keeps it HIGH while idle */
    if (ZE_SPI_PIN_NC != p_cfg->pin_int) {
        gpio.conf[p_cfg->pin_int].mode = ZE_INPUT_ONLY;
        gpio.conf[p_cfg->pin_int].pull = ZE_PULL_UP;
    }

    err = ZE_GPIO_Enable(&gpio);

    /* Pad configuration failed */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* No RSTn pin: nothing to drive */
    if (ZE_SPI_PIN_NC == p_cfg->pin_rst) {
        /* Done */
        return ZE_OK;
    }

    /* Drive RSTn HIGH right away (the output may start LOW) */
    return ZE_GPIO_PinSet((uint32_t)p_cfg->pin_rst, ZE_STAT_HIGH);
}

/** @brief   Reset the chip: hardware reset through RSTn, or MR.RST when RSTn is not wired
 *  @details Hardware: RSTn LOW >= 500 us, HIGH, then PLL lock <= 1 ms.
 *           Software: MR.RST = 1, self-clearing when the reset is over.
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   p_cfg  Configuration
 *  @retval  ZE_OK on success, ZE_ERR_TIMEOUT (MR.RST never cleared), or error code */
static ze_err_t prv_chip_reset(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in ze_w5500_cfg_t ro_ptr p_cfg) {
    ze_err_t err = ZE_OK;
    uint8_t mode_reg = ZE_W5500_MR_RST;
    uint32_t waited_us = 0U;

    /* RSTn wired: hardware reset, every register back to its reset value */
    if (ZE_SPI_PIN_NC != p_cfg->pin_rst) {
        err = ZE_GPIO_PinSet((uint32_t)p_cfg->pin_rst, ZE_STAT_LOW);

        /* RSTn could not be driven */
        if (ZE_OK != err) {
            /* Report */
            return err;
        }

        esp_rom_delay_us(ZE_W5500_RST_LOW_US);
        err = ZE_GPIO_PinSet((uint32_t)p_cfg->pin_rst, ZE_STAT_HIGH);
        esp_rom_delay_us(ZE_W5500_PLL_LOCK_US);

        /* SPI is usable only after the PLL lock wait */
        return err;
    }

    err = prv_reg8_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_MR, ZE_W5500_MR_RST);

    /* SPI write failed */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Poll MR.RST until the chip clears it, bounded by the PLL lock time */
    while ((0U != (mode_reg & (uint8_t)ZE_W5500_MR_RST)) && (waited_us < ZE_W5500_PLL_LOCK_US)) {
        esp_rom_delay_us(PRV_W5500_POLL_STEP_US);
        waited_us += PRV_W5500_POLL_STEP_US;
        err = prv_reg8_read(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_MR, &mode_reg);

        /* SPI read failed */
        if (ZE_OK != err) {
            /* Report */
            return err;
        }
    }

    /* Still in reset after the bound */
    return (0U != (mode_reg & (uint8_t)ZE_W5500_MR_RST)) ? ZE_ERR_TIMEOUT : ZE_OK;
}

/** @brief   Force the PHY operation mode when cfg.is_phy_forced = 1 (Datasheet PHYCFGR)
 *  @details PHYCFGR is written twice: RST = 0 puts the PHY in reset with the new OPMDC, RST = 1 restarts it.
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   p_cfg  Configuration
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_phy_setup(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in ze_w5500_cfg_t ro_ptr p_cfg) {
    ze_err_t err = ZE_OK;
    uint8_t phy_cfg = (uint8_t)((uint8_t)ZE_W5500_PHYCFGR_OPMD | (uint8_t)(p_cfg->phy_opmdc << ZE_W5500_PHYCFGR_OPMDC_SHIFT));

    /* Not forced: keep the mode selected by the PMODE pins */
    if (0U == p_cfg->is_phy_forced) {
        /* Nothing to do */
        return ZE_OK;
    }

    err = prv_reg8_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_PHYCFGR, phy_cfg);

    /* SPI write failed */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Release the PHY reset with the same mode */
    return prv_reg8_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_PHYCFGR, phy_cfg | (uint8_t)ZE_W5500_PHYCFGR_RST);
}

/** @brief   Write MAC (SHAR), gateway (GAR), subnet mask (SUBR) and IPv4 (SIPR)
 *  @details After this step the W5500 already answers ping (MR.PB = 0).
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   p_cfg  Configuration
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_net_setup(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in ze_w5500_cfg_t ro_ptr p_cfg) {
    /* MAC: 6 bytes = 4 bytes at SHAR + 2 bytes at SHAR + 4 */
    ze_err_t err = prv_mac_write(p_ctrl, p_cfg->mac);

    /* Gateway */
    if (ZE_OK == err) {
        err = prv_reg32_bytes_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_GAR, p_cfg->gateway);
    }

    /* Subnet mask */
    if (ZE_OK == err) {
        err = prv_reg32_bytes_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_SUBR, p_cfg->subnet_mask);
    }

    /* Source IPv4 last: the chip is reachable only with a complete setup */
    if (ZE_OK == err) {
        err = prv_reg32_bytes_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_SIPR, p_cfg->ipv4);
    }

    /* First error, or ZE_OK */
    return err;
}

/** @brief   Write Sn_TXBUF_SIZE / Sn_RXBUF_SIZE of all 8 sockets
 *  @details All 8 are written: memory is assigned from socket 0 upward and the reset value is 2 KB each, so a
 *           socket left at its reset value would still take 2 KB (Datasheet Sn_TXBUF_SIZE / Sn_RXBUF_SIZE).
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   p_cfg  Configuration (sizes already checked)
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_buf_setup(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in ze_w5500_cfg_t ro_ptr p_cfg) {
    ze_err_t err = ZE_OK;

    for (uint8_t sock_idx = 0U; (sock_idx < ZE_W5500_SOCK_NUM) && (ZE_OK == err); ++sock_idx) {
        err = prv_reg8_write(p_ctrl, prv_sock_bsb(sock_idx), ZE_W5500_SN_TXBUF_SIZE, p_cfg->sock_tx_kb[sock_idx]);

        /* RX size only if the TX size was written */
        if (ZE_OK == err) {
            err = prv_reg8_write(p_ctrl, prv_sock_bsb(sock_idx), ZE_W5500_SN_RXBUF_SIZE, p_cfg->sock_rx_kb[sock_idx]);
        }
    }

    /* First error, or ZE_OK */
    return err;
}

/** @brief   Interrupt registers: INTLEVEL, IMR, Sn_IMR, clear old IR / Sn_IR flags, then SIMR
 *  @details Only with cfg.irq_cb. Without it Sn_IMR keeps its reset value 0xFF (a 0 bit would also keep the
 *           Sn_IR bit at 0, Datasheet Sn_IMR) and SIMR stays 0, so INTn never asserts.
 *           Flags are cleared before SIMR so no stale event asserts INTn.
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   p_cfg  Configuration
 *  @retval  ZE_OK on success, or ESP-SPI error code */
static ze_err_t prv_int_setup(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in ze_w5500_cfg_t ro_ptr p_cfg) {
    ze_err_t err = ZE_OK;
    uint8_t sock_msk = 0U;

    /* Polling only: keep reset values */
    if (IS_NULL(p_cfg->irq_cb)) {
        /* Nothing to do */
        return ZE_OK;
    }

    err = prv_reg16_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_INTLEVEL, p_cfg->int_level);

    /* Common interrupt mask */
    if (ZE_OK == err) {
        err = prv_reg8_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_IMR, p_cfg->ir_mask);
    }

    /* Write 1 to clear old common flags */
    if (ZE_OK == err) {
        err = prv_reg8_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_IR, ZE_W5500_IR_ALL);
    }

    for (uint8_t sock_idx = 0U; (sock_idx < ZE_W5500_SOCK_NUM) && (ZE_OK == err); ++sock_idx) {

        /* Socket without memory: no interrupt */
        if (!prv_is_sock_buf_set(p_cfg, sock_idx)) {
            /* Next socket */
            continue;
        }

        err = prv_reg8_write(p_ctrl, prv_sock_bsb(sock_idx), ZE_W5500_SN_IMR, p_cfg->sn_imr);

        /* Write 1 to clear old socket flags */
        if (ZE_OK == err) {
            err = prv_reg8_write(p_ctrl, prv_sock_bsb(sock_idx), ZE_W5500_SN_IR, ZE_W5500_SN_IR_ALL);
        }

        sock_msk |= (uint8_t)(1U << sock_idx);
    }

    /* Enable socket interrupts last, all flags are clean now */
    if (ZE_OK == err) {
        err = prv_reg8_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_SIMR, sock_msk);
    }

    /* First error, or ZE_OK */
    return err;
}

/** @brief   INTn falling-edge ISR: forward to cfg.irq_cb, no SPI here (SPI takes a mutex)
 *  @param   p_arg Control block */
static void IRAM_ATTR prv_int_isr(void *p_arg) {
    ze_w5500_ctrl_t const *p_ctrl = (ze_w5500_ctrl_t const *)p_arg;

    /* p_cfg is set before the ISR is attached, check anyway */
    if (IS_NOT_NULL(p_ctrl->p_cfg) && IS_NOT_NULL(p_ctrl->p_cfg->irq_cb)) {
        p_ctrl->p_cfg->irq_cb(p_ctrl->p_cfg->p_irq_ctx);
    }
}

/** @brief   Attach prv_int_isr to the INTn falling edge
 *  @details ESP-GPIO has no ISR API yet, so the ESP-IDF GPIO driver is used here (to move into ESP-GPIO later).
 *           p_ctrl->p_cfg must be set before the call: the ISR may run right after gpio_isr_handler_add().
 *  @param   p_ctrl Control block, p_cfg set
 *  @retval  ZE_OK on success, or ESP-IDF error code (1:1) */
static ze_err_t prv_int_attach(inout ze_w5500_ctrl_t rw_ptr p_ctrl) {
    gpio_num_t pin_int = (gpio_num_t)p_ctrl->p_cfg->pin_int;
    esp_err_t esp_err = gpio_set_intr_type(pin_int, GPIO_INTR_NEGEDGE);

    /* Shared GPIO ISR service: ESP_ERR_INVALID_STATE = already installed by another driver */
    if (ESP_OK == esp_err) {
        esp_err = gpio_install_isr_service(0);
        esp_err = (ESP_ERR_INVALID_STATE == esp_err) ? ESP_OK : esp_err;
    }

    /* Per-pin handler */
    if (ESP_OK == esp_err) {
        esp_err = gpio_isr_handler_add(pin_int, prv_int_isr, p_ctrl);
    }

    /* ze_err_t uses the ESP-IDF codes 1:1 */
    return (ze_err_t)esp_err;
}

/** @brief   Everything after ZE_SPI_Open(): reset, version check, PHY, addresses, buffers, interrupt registers
 *  @param   p_ctrl Control block (SPI opened)
 *  @param   p_cfg  Configuration (checked)
 *  @retval  ZE_OK on success, ZE_W5500_ERR_VERSION, ZE_ERR_TIMEOUT, or error code */
static ze_err_t prv_chip_init(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in ze_w5500_cfg_t ro_ptr p_cfg) {
    ze_err_t err = prv_chip_reset(p_ctrl, p_cfg);
    uint8_t version = 0U;

    /* Chip alive check: VERSIONR is fixed to 0x04 */
    if (ZE_OK == err) {
        err = prv_reg8_read(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_VERSIONR, &version);
    }

    /* 0x00 / 0xFF / random = no chip, MISO open or shorted, wrong SPI mode or clock too high */
    if ((ZE_OK == err) && (ZE_W5500_VERSION != version)) {
        err = ZE_W5500_ERR_VERSION;
    }

    /* PHY operation mode */
    if (ZE_OK == err) {
        err = prv_phy_setup(p_ctrl, p_cfg);
    }

    /* MAC, gateway, subnet mask, IPv4 */
    if (ZE_OK == err) {
        err = prv_net_setup(p_ctrl, p_cfg);
    }

    /* Socket TX / RX buffer sizes */
    if (ZE_OK == err) {
        err = prv_buf_setup(p_ctrl, p_cfg);
    }

    /* Interrupt registers (ISR attached by the caller) */
    if (ZE_OK == err) {
        err = prv_int_setup(p_ctrl, p_cfg);
    }

    /* First error, or ZE_OK */
    return err;
}

/** @brief   Shared body of the 4-byte address setters (SIPR, GAR, SUBR)
 *  @param   p_ctrl  Control block
 *  @param   offset  ZE_W5500_REG_SIPR, ZE_W5500_REG_GAR or ZE_W5500_REG_SUBR
 *  @param   p_bytes 4 bytes, network order
 *  @retval  ZE_OK on success, ZE_ERR_INVALID_ARG, ZE_ERR_NOT_OPENED, or ESP-SPI error code */
static ze_err_t prv_addr_set(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint16_t offset, in uint8_t ro_ptr p_bytes) {
    ze_err_t err = prv_open_check(p_ctrl);

    /* Driver not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* No address given */
    if (IS_NULL(p_bytes)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    /* CPU path: p_bytes may be const data in flash */
    return prv_reg32_bytes_write(p_ctrl, ZE_W5500_BSB_COMMON, offset, p_bytes);
}

/** @brief   Shared body of the 4-byte address getters (SIPR, GAR, SUBR)
 *  @param   p_ctrl  Control block
 *  @param   offset  ZE_W5500_REG_SIPR, ZE_W5500_REG_GAR or ZE_W5500_REG_SUBR
 *  @param   p_bytes 4 bytes, network order
 *  @retval  ZE_OK on success, ZE_ERR_INVALID_ARG, ZE_ERR_NOT_OPENED, or ESP-SPI error code */
static ze_err_t prv_addr_get(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint16_t offset, out uint8_t rw_ptr p_bytes) {
    ze_err_t err = prv_open_check(p_ctrl);

    /* Driver not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Nowhere to store the address */
    if (IS_NULL(p_bytes)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    /* MSB first into p_bytes[0] */
    return prv_reg32_bytes_read(p_ctrl, ZE_W5500_BSB_COMMON, offset, p_bytes);
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

ze_err_t ZE_W5500_Open(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in ze_w5500_cfg_t ro_ptr p_cfg) {
    ze_err_t err = ZE_OK;

    /* Reject NULL arguments */
    if (IS_NULL(p_ctrl) || IS_NULL(p_cfg)) {
        /* Nothing to open */
        return ZE_ERR_INVALID_ARG;
    }

    /* Opening twice would leak the SPI device */
    if ((uint8_t)ZE_W5500_STATE_CLOSED != p_ctrl->state) {
        /* Caller must Close first */
        return ZE_ERR_ALREADY_OPENED;
    }

    /* 1. Check everything before touching the hardware: no cleanup needed on failure */
    err = prv_cfg_check(p_cfg);

    /* Invalid configuration */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* 2. RSTn / INTn pads */
    err = prv_gpio_setup(p_cfg);

    /* Pins could not be configured */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* 3. SPI bus and device */
    err = ZE_SPI_Open(&p_ctrl->spi, &p_cfg->spi);

    /* SPI not opened: nothing else to release */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* 4..9. Reset, VERSIONR, PHY, addresses, buffers, interrupt registers */
    err = prv_chip_init(p_ctrl, p_cfg);

    /* 9. ISR last: flags are clean and p_cfg is visible before the first possible interrupt */
    p_ctrl->p_cfg = p_cfg;
    if ((ZE_OK == err) && IS_NOT_NULL(p_cfg->irq_cb)) {
        err = prv_int_attach(p_ctrl);
    }

    /* Any failure after ZE_SPI_Open(): roll back so a later Open can retry */
    if (ZE_OK != err) {

        /* Hold the chip in reset */
        if (ZE_SPI_PIN_NC != p_cfg->pin_rst) {
            (void)ZE_GPIO_PinSet((uint32_t)p_cfg->pin_rst, ZE_STAT_LOW);
        }

        (void)ZE_SPI_Close(&p_ctrl->spi);
        p_ctrl->p_cfg = NULL;

        /* Report the first error */
        return err;
    }

    /* 10. Ready. The link may still be down: check with ZE_W5500_StatusRead() */
    p_ctrl->state = (uint8_t)ZE_W5500_STATE_OPENED;

    /* Chip ready */
    return ZE_OK;
}

ze_err_t ZE_W5500_Close(inout ze_w5500_ctrl_t rw_ptr p_ctrl) {
    ze_err_t err = prv_open_check(p_ctrl);
    ze_w5500_cfg_t const *p_cfg = NULL;

    /* NULL or not opened: nothing to close */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    p_cfg = p_ctrl->p_cfg;

    /* 1. ISR first: after this no interrupt reads p_ctrl->p_cfg (cleared at the end) */
    if (IS_NOT_NULL(p_cfg->irq_cb)) {
        err = (ze_err_t)gpio_isr_handler_remove((gpio_num_t)p_cfg->pin_int);
    }

    /* 2. Mask every interrupt source on the chip side, INTn stays high (every step runs, the first error is kept) */
    err = prv_first_err(err, prv_reg8_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_SIMR, 0x00U));
    err = prv_first_err(err, prv_reg8_write(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_IMR, 0x00U));

    /* 3. Close every socket that has memory (needed when RSTn is not wired) */
    for (uint8_t sock_idx = 0U; sock_idx < ZE_W5500_SOCK_NUM; ++sock_idx) {

        /* 0 KB socket: never opened */
        if (!prv_is_sock_buf_set(p_cfg, sock_idx)) {
            /* Next socket */
            continue;
        }

        err = prv_first_err(err, prv_sock_close(p_ctrl, sock_idx));
    }

    /* 4. Hold the chip in reset: silent on the wire until the next Open (RSTn has an internal pull-up, so the pin
     *    stays driven LOW instead of being released) */
    if (ZE_SPI_PIN_NC != p_cfg->pin_rst) {
        err = prv_first_err(err, ZE_GPIO_PinSet((uint32_t)p_cfg->pin_rst, ZE_STAT_LOW));
    }

    /* 5. Free the SPI device and bus */
    err = prv_first_err(err, ZE_SPI_Close(&p_ctrl->spi));

    /* 6. Closed even if a step failed, so a later Open can retry */
    p_ctrl->p_cfg = NULL;
    p_ctrl->state = (uint8_t)ZE_W5500_STATE_CLOSED;

    /* First error, or ZE_OK */
    return err;
}

ze_err_t ZE_W5500_StatusRead(inout ze_w5500_ctrl_t rw_ptr p_ctrl, out ze_w5500_status_t rw_ptr p_status) {
    ze_err_t err = prv_open_check(p_ctrl);

    /* Driver not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Nowhere to store the snapshot */
    if (IS_NULL(p_status)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    err = prv_reg8_read(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_VERSIONR, &p_status->version);

    /* PHY configuration and link status */
    if (ZE_OK == err) {
        err = prv_reg8_read(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_PHYCFGR, &p_status->phycfgr);
    }

    /* Common interrupt flags */
    if (ZE_OK == err) {
        err = prv_reg8_read(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_IR, &p_status->ir);
    }

    /* Socket interrupt summary, bit n = socket n */
    if (ZE_OK == err) {
        err = prv_reg8_read(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_SIR, &p_status->sir);
    }

    /* SPD / DPX only mean something while the link is up. Nothing is cleared here: the caller clears IR (write 1)
     * and each Sn_IR, and loops until IR == 0 and SIR == 0, because INTn stays low until then (no new edge). */
    if (ZE_OK == err) {
        p_status->is_link_up = (0U != (p_status->phycfgr & (uint8_t)ZE_W5500_PHYCFGR_LNK)) ? 1U : 0U;
        p_status->is_100m = (0U != (p_status->phycfgr & (uint8_t)ZE_W5500_PHYCFGR_SPD)) ? 1U : 0U;
        p_status->is_full_duplex = (0U != (p_status->phycfgr & (uint8_t)ZE_W5500_PHYCFGR_DPX)) ? 1U : 0U;
    }

    /* First error, or ZE_OK */
    return err;
}

ze_err_t ZE_W5500_IPv4Set(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t ro_ptr p_ipv4) {
    /* With SIPR, SUBR and GAR set, the W5500 answers ping by itself (MR.PB = 0): a quick bring-up test */
    return prv_addr_set(p_ctrl, ZE_W5500_REG_SIPR, p_ipv4);
}

ze_err_t ZE_W5500_IPv4Get(inout ze_w5500_ctrl_t rw_ptr p_ctrl, out uint8_t rw_ptr p_ipv4) {
    /* Source IP */
    return prv_addr_get(p_ctrl, ZE_W5500_REG_SIPR, p_ipv4);
}

ze_err_t ZE_W5500_IPv4GWSet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t ro_ptr p_gateway) {
    /* Gateway */
    return prv_addr_set(p_ctrl, ZE_W5500_REG_GAR, p_gateway);
}

ze_err_t ZE_W5500_IPv4GWGet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, out uint8_t rw_ptr p_gateway) {
    /* Gateway */
    return prv_addr_get(p_ctrl, ZE_W5500_REG_GAR, p_gateway);
}

ze_err_t ZE_W5500_IPv4SubNetMaskSet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t ro_ptr p_mask) {
    /* Subnet mask */
    return prv_addr_set(p_ctrl, ZE_W5500_REG_SUBR, p_mask);
}

ze_err_t ZE_W5500_IPv4SubNetMaskGet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, out uint8_t rw_ptr p_mask) {
    /* Subnet mask */
    return prv_addr_get(p_ctrl, ZE_W5500_REG_SUBR, p_mask);
}

ze_err_t ZE_W5500_MacSet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t ro_ptr p_mac) {
    ze_err_t err = prv_open_check(p_ctrl);

    /* Driver not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* No MAC given */
    if (IS_NULL(p_mac)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    /* Locally administered unicast MAC recommended: first byte bit 1 = 1, bit 0 = 0, e.g. 02:5A:45:00:00:01 */
    return prv_mac_write(p_ctrl, p_mac);
}

ze_err_t ZE_W5500_MacGet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, out uint8_t rw_ptr p_mac) {
    ze_err_t err = prv_open_check(p_ctrl);
    uint16_t mac_tail = 0U;

    /* Driver not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Nowhere to store the MAC */
    if (IS_NULL(p_mac)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    /* 4 bytes at SHAR, then 2 bytes at SHAR + 4 */
    err = prv_reg32_bytes_read(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_SHAR, &p_mac[0]);

    /* Tail only if the head was read */
    if (ZE_OK == err) {
        err = prv_reg16_read(p_ctrl, ZE_W5500_BSB_COMMON, (uint16_t)(ZE_W5500_REG_SHAR + 4U), &mac_tail);
    }

    /* MSB = p_mac[4] */
    if (ZE_OK == err) {
        p_mac[4] = (uint8_t)(mac_tail >> 8U);
        p_mac[5] = (uint8_t)mac_tail;
    }

    /* First error, or ZE_OK */
    return err;
}

ze_err_t ZE_W5500_IPv4UDPPortSet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, in uint16_t port) {
    ze_err_t err = prv_sock_check(p_ctrl, sock_idx);

    /* Driver or socket not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Sn_PORT is latched by OPEN: on an opened socket the new port is used only after CLOSE + OPEN */
    return prv_reg16_write(p_ctrl, prv_sock_bsb(sock_idx), ZE_W5500_SN_PORT, port);
}

ze_err_t ZE_W5500_IPv4UDPPortGet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, out uint16_t rw_ptr p_port) {
    ze_err_t err = prv_sock_check(p_ctrl, sock_idx);

    /* Driver or socket not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Nowhere to store the port */
    if (IS_NULL(p_port)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    /* Host order out */
    return prv_reg16_read(p_ctrl, prv_sock_bsb(sock_idx), ZE_W5500_SN_PORT, p_port);
}

ze_err_t ZE_W5500_UDPOpen(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, in uint16_t port) {
    ze_err_t err = prv_sock_check(p_ctrl, sock_idx);
    uint8_t bsb = 0U;

    /* Driver or socket not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Port 0 is not a valid UDP source port */
    if (0U == port) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    bsb = prv_sock_bsb(sock_idx);

    /* 1. OPEN only works from SOCK_CLOSED */
    err = prv_sock_close(p_ctrl, sock_idx);

    /* 2. Protocol UDP, no BCASTB / MULTI flag: unicast and broadcast are received */
    if (ZE_OK == err) {
        err = prv_reg8_write(p_ctrl, bsb, ZE_W5500_SN_MR, (uint8_t)ZE_W5500_SN_MR_UDP);
    }

    /* 3. Source port, latched by OPEN */
    if (ZE_OK == err) {
        err = prv_reg16_write(p_ctrl, bsb, ZE_W5500_SN_PORT, port);
    }

    /* 4. OPEN */
    if (ZE_OK == err) {
        err = prv_sock_cmd(p_ctrl, sock_idx, (uint8_t)ZE_W5500_SN_CR_OPEN);
    }

    /* 5. Accepted is not done: the socket is usable once Sn_SR = SOCK_UDP (0x22) */
    if (ZE_OK == err) {
        err = prv_reg8_wait(p_ctrl, bsb, ZE_W5500_SN_SR, (uint8_t)ZE_W5500_SOCK_UDP, ZE_W5500_CMD_TIMEOUT_US);
    }

    /* First error, or ZE_OK */
    return err;
}

ze_err_t ZE_W5500_UDPOpenMulticast(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, in uint16_t port,
                                   in uint8_t ro_ptr p_group_ip, in uint8_t is_unicast_blocked) {
    ze_err_t err = prv_sock_check(p_ctrl, sock_idx);
    uint8_t bsb = 0U;
    uint8_t mode = (uint8_t)ZE_W5500_SN_MR_UDP | (uint8_t)ZE_W5500_SN_MR_MULTI; /* MC = 0: IGMPv2 */
    uint8_t mac[ZE_W5500_MAC_SIZE] = {0};

    /* Driver or socket not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Port 0 is not valid, the group must be a class D address */
    if ((0U == port) || IS_NULL(p_group_ip) || (p_group_ip[0] < ZE_W5500_MCAST_IP_MIN) ||
        (p_group_ip[0] > ZE_W5500_MCAST_IP_MAX)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    /* Only group datagrams: lets the caller tell multicast from unicast by the socket */
    if (0U != is_unicast_blocked) {
        mode |= (uint8_t)ZE_W5500_SN_MR_UCASTB;
    }

    /* Group MAC: 01:00:5E, then the low 23 bits of the group IP */
    mac[0] = PRV_W5500_MCAST_MAC0;
    mac[1] = PRV_W5500_MCAST_MAC1;
    mac[2] = PRV_W5500_MCAST_MAC2;
    mac[3] = (uint8_t)(p_group_ip[1] & PRV_W5500_MCAST_IP1_MSK);
    mac[4] = p_group_ip[2];
    mac[5] = p_group_ip[3];
    bsb = prv_sock_bsb(sock_idx);

    /* 1. OPEN only works from SOCK_CLOSED */
    err = prv_sock_close(p_ctrl, sock_idx);

    /* 2. Protocol UDP + MULTI (+ UCASTB) */
    if (ZE_OK == err) {
        err = prv_reg8_write(p_ctrl, bsb, ZE_W5500_SN_MR, mode);
    }

    /* 3. Source port, latched by OPEN */
    if (ZE_OK == err) {
        err = prv_reg16_write(p_ctrl, bsb, ZE_W5500_SN_PORT, port);
    }

    /* 4. Group IP and port before OPEN (Datasheet Sn_MR.MULTI) */
    if (ZE_OK == err) {
        err = prv_reg32_bytes_write(p_ctrl, bsb, ZE_W5500_SN_DIPR, p_group_ip);
    }
    if (ZE_OK == err) {
        err = prv_reg16_write(p_ctrl, bsb, ZE_W5500_SN_DPORT, port);
    }

    /* 5. Group MAC: 4 bytes, then the last 2 (no 6-byte CPU-path SPI call) */
    if (ZE_OK == err) {
        err = prv_reg32_bytes_write(p_ctrl, bsb, ZE_W5500_SN_DHAR, &mac[0]);
    }
    if (ZE_OK == err) {
        err = prv_reg16_write(p_ctrl, bsb, (uint16_t)(ZE_W5500_SN_DHAR + 4U),
                              (uint16_t)(((uint16_t)mac[4] << 8U) | (uint16_t)mac[5]));
    }

    /* 6. OPEN: the chip sends the IGMP Join */
    if (ZE_OK == err) {
        err = prv_sock_cmd(p_ctrl, sock_idx, (uint8_t)ZE_W5500_SN_CR_OPEN);
    }

    /* 7. Usable once Sn_SR = SOCK_UDP (0x22) */
    if (ZE_OK == err) {
        err = prv_reg8_wait(p_ctrl, bsb, ZE_W5500_SN_SR, (uint8_t)ZE_W5500_SOCK_UDP, ZE_W5500_CMD_TIMEOUT_US);
    }

    /* First error, or ZE_OK */
    return err;
}

ze_err_t ZE_W5500_UDPClose(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx) {
    ze_err_t err = prv_sock_check(p_ctrl, sock_idx);

    /* Driver or socket not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* CLOSE, wait SOCK_CLOSED, drop old flags */
    return prv_sock_close(p_ctrl, sock_idx);
}

ze_err_t ZE_W5500_UDPSendTo(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, in uint8_t ro_ptr p_dst_ip,
                            in uint16_t dst_port, in void ro_ptr p_data, in ze_size_t len) {
    ze_err_t err = prv_sock_check(p_ctrl, sock_idx);
    uint8_t bsb = 0U;
    uint8_t reg = 0U;
    uint16_t free_size = 0U;
    uint16_t tx_wr = 0U;
    uint32_t waited_us = 0U;
    uint8_t const done_msk = (uint8_t)ZE_W5500_SN_IR_SEND_OK | (uint8_t)ZE_W5500_SN_IR_TIMEOUT;

    /* Driver or socket not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Destination and payload are required */
    if (IS_NULL(p_dst_ip) || IS_NULL(p_data)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    /* 1. One datagram must fit one Ethernet frame and the socket TX buffer (0 KB TX = receive-only socket) */
    if ((0U == len) || (len > ZE_W5500_UDP_MAX_SIZE) ||
        (len > ((uint32_t)p_ctrl->p_cfg->sock_tx_kb[sock_idx] * PRV_W5500_KB_TO_BYTE))) {
        /* Reject */
        return ZE_ERR_INVALID_SIZE;
    }

    bsb = prv_sock_bsb(sock_idx);
    err = prv_reg8_read(p_ctrl, bsb, ZE_W5500_SN_SR, &reg);

    /* SPI failed */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* SEND on a socket that is not open would only end in a 2 s timeout */
    if ((uint8_t)ZE_W5500_SOCK_UDP != reg) {
        /* Call ZE_W5500_UDPOpen first */
        return ZE_ERR_INVALID_STATE;
    }

    err = prv_reg8_read(p_ctrl, ZE_W5500_BSB_COMMON, ZE_W5500_REG_PHYCFGR, &reg);

    /* SPI failed */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* No cable / no partner: nothing can leave */
    if (0U == (reg & (uint8_t)ZE_W5500_PHYCFGR_LNK)) {
        /* Report */
        return ZE_W5500_ERR_LINK;
    }

    /* 2. Free space: the previous datagram may still be in the buffer */
    err = prv_reg16_read_stable(p_ctrl, bsb, ZE_W5500_SN_TX_FSR, &free_size);

    /* Poll until it fits, the bound is reached, or SPI fails */
    while ((ZE_OK == err) && (free_size < len) && (waited_us < ZE_W5500_CMD_TIMEOUT_US)) {
        waited_us = prv_poll_wait(waited_us);
        err = prv_reg16_read_stable(p_ctrl, bsb, ZE_W5500_SN_TX_FSR, &free_size);
    }

    /* SPI failed or still no room */
    if ((ZE_OK != err) || (free_size < len)) {
        /* Report */
        return (ZE_OK != err) ? err : ZE_ERR_TIMEOUT;
    }

    /* 3. Destination IP (p_dst_ip[0] first) and port, used by the next SEND */
    err = prv_reg32_bytes_write(p_ctrl, bsb, ZE_W5500_SN_DIPR, p_dst_ip);

    /* Destination port */
    if (ZE_OK == err) {
        err = prv_reg16_write(p_ctrl, bsb, ZE_W5500_SN_DPORT, dst_port);
    }

    /* 4. Where the payload goes in the TX buffer */
    if (ZE_OK == err) {
        err = prv_reg16_read(p_ctrl, bsb, ZE_W5500_SN_TX_WR, &tx_wr);
    }

    /* 5. Payload in one DMA frame. The W5500 wraps tx_wr inside the socket buffer by itself */
    if (ZE_OK == err) {
        err = ZE_SPI_BytesWrite(&p_ctrl->spi,
                                ZE_W5500_SPI_ADDR(tx_wr, ZE_W5500_BSB_SOCK(sock_idx, ZE_W5500_BLK_SOCK_TX), ZE_W5500_CTRL_RWB_WRITE),
                                p_data, len);
    }

    /* 6. Move the write pointer past the payload (16-bit overflow is intended) */
    if (ZE_OK == err) {
        err = prv_reg16_write(p_ctrl, bsb, ZE_W5500_SN_TX_WR, (uint16_t)(tx_wr + (uint16_t)len));
    }

    /* 7. Drop old results, then SEND */
    if (ZE_OK == err) {
        err = prv_reg8_write(p_ctrl, bsb, ZE_W5500_SN_IR, done_msk);
    }

    /* SEND: ARP for p_dst_ip first, then the datagram */
    if (ZE_OK == err) {
        err = prv_sock_cmd(p_ctrl, sock_idx, (uint8_t)ZE_W5500_SN_CR_SEND);
    }

    /* SPI failed or SEND not accepted */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* 8. Sn_CR == 0 only means accepted: wait SEND_OK or TIMEOUT (ARP failed after ARPTO, 1.8 s by default) */
    waited_us = 0U;
    err = prv_reg8_read(p_ctrl, bsb, ZE_W5500_SN_IR, &reg);

    /* Poll until one result shows, the bound is reached, or SPI fails */
    while ((ZE_OK == err) && (0U == (reg & done_msk)) && (waited_us < ZE_W5500_SEND_TIMEOUT_US)) {
        waited_us = prv_poll_wait(waited_us);
        err = prv_reg8_read(p_ctrl, bsb, ZE_W5500_SN_IR, &reg);
    }

    /* SPI failed */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* No result at all: Sn_IMR without SEND_OK / TIMEOUT also keeps these Sn_IR bits at 0 */
    if (0U == (reg & done_msk)) {
        /* Report */
        return ZE_ERR_TIMEOUT;
    }

    err = prv_reg8_write(p_ctrl, bsb, ZE_W5500_SN_IR, (uint8_t)(reg & done_msk));

    /* SPI failed while clearing the result */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* SEND_OK = on the wire, TIMEOUT = destination did not answer ARP */
    return (0U != (reg & (uint8_t)ZE_W5500_SN_IR_SEND_OK)) ? ZE_OK : ZE_ERR_TIMEOUT;
}

ze_err_t ZE_W5500_UDPRecvFrom(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, out uint8_t rw_ptr p_src_ip,
                              out uint16_t rw_ptr p_src_port, out void rw_ptr p_buf, in ze_size_t buf_size,
                              out ze_size_t rw_ptr p_len) {
    ze_err_t err = prv_sock_check(p_ctrl, sock_idx);
    uint8_t bsb = 0U;
    uint8_t rx_bsb = 0U;
    uint16_t rsr = 0U;
    uint16_t rx_rd = 0U;
    uint16_t data_len = 0U;
    ze_dword_t hdr = {0};

    /* Driver or socket not usable */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Every output is required */
    if (IS_NULL(p_src_ip) || IS_NULL(p_src_port) || IS_NULL(p_buf) || IS_NULL(p_len)) {
        /* Reject */
        return ZE_ERR_INVALID_ARG;
    }

    *p_len = 0U;
    bsb = prv_sock_bsb(sock_idx);
    rx_bsb = ZE_W5500_BSB_SOCK(sock_idx, ZE_W5500_BLK_SOCK_RX);

    /* 1. Bytes waiting in the RX buffer (headers + payloads of every datagram) */
    err = prv_reg16_read_stable(p_ctrl, bsb, ZE_W5500_SN_RX_RSR, &rsr);

    /* SPI failed, or not even one header waiting */
    if ((ZE_OK != err) || (rsr < ZE_W5500_UDP_HDR_SIZE)) {
        /* Report, *p_len = 0 means no datagram */
        return err;
    }

    /* 2. Start of the oldest datagram */
    err = prv_reg16_read(p_ctrl, bsb, ZE_W5500_SN_RX_RD, &rx_rd);

    /* 3. 8-byte header: IP[0..3], port (MSB first), payload length (MSB first). DWordRead = CPU path, MSB first */
    if (ZE_OK == err) {
        err = ZE_SPI_DWordRead(&p_ctrl->spi, ZE_W5500_SPI_ADDR(rx_rd, rx_bsb, ZE_W5500_CTRL_RWB_READ), &hdr);
    }

    /* SPI failed: nothing consumed, the datagram stays */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    data_len = (uint16_t)hdr.dword;

    /* The header claims more than what is waiting: the buffer content is not a valid datagram */
    if (((uint32_t)ZE_W5500_UDP_HDR_SIZE + data_len) > rsr) {
        /* Recover with ZE_W5500_UDPClose + ZE_W5500_UDPOpen */
        return ZE_ERR_INVALID_STATE;
    }

    p_src_ip[0] = (uint8_t)(hdr.dword >> 56U);
    p_src_ip[1] = (uint8_t)(hdr.dword >> 48U);
    p_src_ip[2] = (uint8_t)(hdr.dword >> 40U);
    p_src_ip[3] = (uint8_t)(hdr.dword >> 32U);
    *p_src_port = (uint16_t)(hdr.dword >> 16U);

    /* 4. Payload in one DMA frame, only if it fits. The W5500 wraps the offset inside the socket buffer by itself */
    if ((0U != data_len) && (data_len <= buf_size)) {
        err = ZE_SPI_BytesRead(&p_ctrl->spi,
                               ZE_W5500_SPI_ADDR((uint16_t)(rx_rd + ZE_W5500_UDP_HDR_SIZE), rx_bsb, ZE_W5500_CTRL_RWB_READ),
                               p_buf, data_len);
    }

    /* SPI failed: nothing consumed, the datagram stays */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* 5. Always move past this datagram (even a dropped one), or it is read again and the buffer fills up */
    err = prv_reg16_write(p_ctrl, bsb, ZE_W5500_SN_RX_RD, (uint16_t)(rx_rd + ZE_W5500_UDP_HDR_SIZE + data_len));

    /* RECV tells the chip the space is free again */
    if (ZE_OK == err) {
        err = prv_sock_cmd(p_ctrl, sock_idx, (uint8_t)ZE_W5500_SN_CR_RECV);
    }

    /* SPI failed or RECV not accepted */
    if (ZE_OK != err) {
        /* Report */
        return err;
    }

    /* Too long for p_buf: dropped, *p_len stays 0 */
    if (data_len > buf_size) {
        /* Report */
        return ZE_ERR_INVALID_SIZE;
    }

    /* One datagram delivered. Call again until *p_len == 0, then clear Sn_IR.RECV */
    *p_len = data_len;
    return ZE_OK;
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/