/********************************************************************************************************************************
 * @file W5500_Regs.h
 * @ingroup W5500
 * @brief Register map of the WIZnet W5500 (W5500 Datasheet Version 1.1.0)
 * @details
 *      SPI frame (chapter 2.2): [16-bit offset address][control byte][payload], MSB first, SPI mode 0 or 3.
 *      Control byte: BSB[4:0] (bits 7..3) | RWB (bit 2, 1 = write) | OM[1:0] (bits 1..0, 00 = VDM).
 *      With ESP-SPI addr_bits = 24, the address phase value is ZE_W5500_SPI_ADDR(offset, bsb, rwb).
 *      Multi-byte registers are big-endian: lowest offset = MSB (e.g. Sn_PORT 5000 = 0x13 @0x0004, 0x88 @0x0005).
 *      Rules from chapter 4:
 *        - MR.RST = 1 re-initializes all registers, the bit clears itself when the reset is done.
 *        - IR: write 1 to clear a bit. INTn stays low while IR != 0x00.
 *        - SIR bit n stays 1 until Sn_IR is cleared (write 1 to the Sn_IR bits). INTn stays low while SIR != 0x00.
 *        - Sn_IMR resets to 0xFF, IMR and SIMR reset to 0x00 (all socket interrupts masked at INTn).
 *        - INTLEVEL: Interrupt Assert Wait Time = (INTLEVEL + 1) x 4 x T_PLL_CLK (PLL_CLK = 150 MHz) when > 0.
 *        - Sn_CR returns to 0x00 when the command is accepted, the command may still run: check Sn_SR / Sn_IR.
 *        - Sn_PORT (and Sn_DIPR / Sn_DPORT) must be set before Sn_CR = OPEN.
 *        - Sn_TXBUF_SIZE / Sn_RXBUF_SIZE: 0, 1, 2, 4, 8, 16 KB, sum of all sockets <= 16 KB each, assigned from
 *          socket 0 to socket 7. Reset value 2 KB per socket.
 *        - PHYCFGR: after POR / RSTn the PHY mode comes from the PMODE[2:0] pins. To force a mode, write OPMD = 1
 *          + OPMDC with RST = 0, then RST = 1.
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __ETH_W5500_W5500_REGS_H__
#define __ETH_W5500_W5500_REGS_H__

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdint.h>

#include "Common/Base/All.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_HEADER

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_W5500_SPI_ADDR_BITS          (24U)   /*!< 16-bit offset + 8-bit control byte */
#define ZE_W5500_CTRL_BSB_SHIFT         (3U)
#define ZE_W5500_CTRL_RWB_WRITE         (0x04U)
#define ZE_W5500_CTRL_RWB_READ          (0x00U)
#define ZE_W5500_CTRL_OM_VDM            (0x00U) /*!< Variable length payload, CS frames the transfer */
#define ZE_W5500_CTRL_ADDR_SHIFT        (8U)
#define ZE_W5500_PHYCFGR_OPMDC_SHIFT    (3U)
#define ZE_W5500_IR_ALL                 (0xF0U) /*!< IR bits 7..4, bits 3..0 reserved */
#define ZE_W5500_SN_IR_ALL              (0x1FU) /*!< Sn_IR bits 4..0, bits 7..5 reserved */
#define ZE_W5500_RTR_UNIT_US            (100U)  /*!< RTR unit, reset value 2000 = 200 ms */

/** @brief   Block Select value of socket n (Table in chapter 2.2.2)
 *  @param   sock Socket index 0..7
 *  @param   blk  ZE_W5500_BLK_SOCK_REG, ZE_W5500_BLK_SOCK_TX or ZE_W5500_BLK_SOCK_RX */
#define ZE_W5500_BSB_SOCK(sock, blk)    ((uint8_t)(((uint8_t)(sock) << 2U) + (uint8_t)(blk)))

/** @brief   Build the control byte
 *  @param   bsb Block Select value (ZE_W5500_BSB_COMMON or ZE_W5500_BSB_SOCK())
 *  @param   rwb ZE_W5500_CTRL_RWB_READ or ZE_W5500_CTRL_RWB_WRITE */
#define ZE_W5500_CTRL(bsb, rwb)         ((uint8_t)(((uint8_t)(bsb) << ZE_W5500_CTRL_BSB_SHIFT) | (rwb) | ZE_W5500_CTRL_OM_VDM))

/** @brief   Build the 24-bit ESP-SPI address phase value: offset (16 bit) followed by the control byte
 *  @param   offset Register offset inside the block
 *  @param   bsb    Block Select value
 *  @param   rwb    ZE_W5500_CTRL_RWB_READ or ZE_W5500_CTRL_RWB_WRITE */
#define ZE_W5500_SPI_ADDR(offset, bsb, rwb)                                                                                      \
    ((((uint32_t)(offset)) << ZE_W5500_CTRL_ADDR_SHIFT) | (uint32_t)ZE_W5500_CTRL((bsb), (rwb)))

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief  Block Select values, BSB[4:0] */
typedef enum e_ze_w5500_bsb {
    ZE_W5500_BSB_COMMON   = 0x00,
    ZE_W5500_BLK_SOCK_REG = 0x01, /*!< Socket n register block = (n << 2) + 1 */
    ZE_W5500_BLK_SOCK_TX  = 0x02, /*!< Socket n TX buffer block = (n << 2) + 2 */
    ZE_W5500_BLK_SOCK_RX  = 0x03, /*!< Socket n RX buffer block = (n << 2) + 3; (n << 2) + 0 is reserved */
} ze_w5500_bsb_t;

/** @brief  Common register offsets (Table 3) */
typedef enum e_ze_w5500_common_reg {
    ZE_W5500_REG_MR       = 0x0000,
    ZE_W5500_REG_GAR      = 0x0001, /*!< Gateway IP, 4 bytes */
    ZE_W5500_REG_SUBR     = 0x0005, /*!< Subnet mask, 4 bytes */
    ZE_W5500_REG_SHAR     = 0x0009, /*!< Source MAC, 6 bytes */
    ZE_W5500_REG_SIPR     = 0x000F, /*!< Source IP, 4 bytes */
    ZE_W5500_REG_INTLEVEL = 0x0013, /*!< Interrupt low level timer, 2 bytes */
    ZE_W5500_REG_IR       = 0x0015,
    ZE_W5500_REG_IMR      = 0x0016,
    ZE_W5500_REG_SIR      = 0x0017,
    ZE_W5500_REG_SIMR     = 0x0018,
    ZE_W5500_REG_RTR      = 0x0019, /*!< Retry time, 2 bytes, unit 100 us */
    ZE_W5500_REG_RCR      = 0x001B,
    ZE_W5500_REG_UIPR     = 0x0028, /*!< Unreachable IP, 4 bytes */
    ZE_W5500_REG_UPORTR   = 0x002C, /*!< Unreachable port, 2 bytes */
    ZE_W5500_REG_PHYCFGR  = 0x002E,
    ZE_W5500_REG_VERSIONR = 0x0039,
} ze_w5500_common_reg_t;

/** @brief  Socket n register offsets (Table 4) */
typedef enum e_ze_w5500_sock_reg {
    ZE_W5500_SN_MR         = 0x0000,
    ZE_W5500_SN_CR         = 0x0001,
    ZE_W5500_SN_IR         = 0x0002,
    ZE_W5500_SN_SR         = 0x0003,
    ZE_W5500_SN_PORT       = 0x0004, /*!< Source port, 2 bytes */
    ZE_W5500_SN_DHAR       = 0x0006, /*!< Destination MAC, 6 bytes */
    ZE_W5500_SN_DIPR       = 0x000C, /*!< Destination IP, 4 bytes */
    ZE_W5500_SN_DPORT      = 0x0010, /*!< Destination port, 2 bytes */
    ZE_W5500_SN_MSSR       = 0x0012, /*!< Maximum segment size, 2 bytes */
    ZE_W5500_SN_TOS        = 0x0015,
    ZE_W5500_SN_TTL        = 0x0016,
    ZE_W5500_SN_RXBUF_SIZE = 0x001E, /*!< KB: 0, 1, 2, 4, 8, 16 */
    ZE_W5500_SN_TXBUF_SIZE = 0x001F, /*!< KB: 0, 1, 2, 4, 8, 16 */
    ZE_W5500_SN_TX_FSR     = 0x0020, /*!< TX free size, 2 bytes, read twice until equal */
    ZE_W5500_SN_TX_RD      = 0x0022, /*!< TX read pointer (W5500 side), 2 bytes, read only */
    ZE_W5500_SN_TX_WR      = 0x0024, /*!< TX write pointer (host side), 2 bytes */
    ZE_W5500_SN_RX_RSR     = 0x0026, /*!< RX received size, 2 bytes, read twice until equal */
    ZE_W5500_SN_RX_RD      = 0x0028, /*!< RX read pointer (host side), 2 bytes */
    ZE_W5500_SN_RX_WR      = 0x002A, /*!< RX write pointer (W5500 side), 2 bytes, read only */
    ZE_W5500_SN_IMR        = 0x002C,
    ZE_W5500_SN_FRAG       = 0x002D, /*!< IP fragment offset, 2 bytes */
    ZE_W5500_SN_KPALVTR    = 0x002F,
} ze_w5500_sock_reg_t;

/** @brief  MR bits */
typedef enum e_ze_w5500_mr_bit {
    ZE_W5500_MR_FARP  = 0x02,
    ZE_W5500_MR_PPPOE = 0x08,
    ZE_W5500_MR_PB    = 0x10, /*!< Ping block */
    ZE_W5500_MR_WOL   = 0x20,
    ZE_W5500_MR_RST   = 0x80, /*!< Software reset, self-clearing */
} ze_w5500_mr_bit_t;

/** @brief  IR / IMR bits */
typedef enum e_ze_w5500_ir_bit {
    ZE_W5500_IR_MP       = 0x10, /*!< Magic packet */
    ZE_W5500_IR_PPPOE    = 0x20,
    ZE_W5500_IR_UNREACH  = 0x40,
    ZE_W5500_IR_CONFLICT = 0x80, /*!< IP conflict */
} ze_w5500_ir_bit_t;

/** @brief  PHYCFGR bits */
typedef enum e_ze_w5500_phycfgr_bit {
    ZE_W5500_PHYCFGR_LNK  = 0x01, /*!< 1 = link up */
    ZE_W5500_PHYCFGR_SPD  = 0x02, /*!< 1 = 100 Mbps */
    ZE_W5500_PHYCFGR_DPX  = 0x04, /*!< 1 = full duplex */
    ZE_W5500_PHYCFGR_OPMD = 0x40, /*!< 1 = mode from OPMDC, 0 = mode from PMODE pins */
    ZE_W5500_PHYCFGR_RST  = 0x80, /*!< 0 = PHY reset, set back to 1 after the reset */
} ze_w5500_phycfgr_bit_t;

/** @brief  PHYCFGR.OPMDC[2:0] (bits 5..3), use (value << ZE_W5500_PHYCFGR_OPMDC_SHIFT) */
typedef enum e_ze_w5500_opmdc {
    ZE_W5500_OPMDC_10BT_HD       = 0x00,
    ZE_W5500_OPMDC_10BT_FD       = 0x01,
    ZE_W5500_OPMDC_100BT_HD      = 0x02,
    ZE_W5500_OPMDC_100BT_FD      = 0x03,
    ZE_W5500_OPMDC_100BT_HD_AUTO = 0x04,
    ZE_W5500_OPMDC_POWER_DOWN    = 0x06,
    ZE_W5500_OPMDC_ALL_AUTO      = 0x07, /*!< All capable, auto-negotiation enabled */
} ze_w5500_opmdc_t;

/** @brief  Sn_MR protocol P[3:0] and flag bits */
typedef enum e_ze_w5500_sn_mr {
    ZE_W5500_SN_MR_CLOSE  = 0x00,
    ZE_W5500_SN_MR_TCP    = 0x01,
    ZE_W5500_SN_MR_UDP    = 0x02,
    ZE_W5500_SN_MR_MACRAW = 0x04,
    ZE_W5500_SN_MR_UCASTB = 0x10, /*!< UDP + MULTI: block unicast */
    ZE_W5500_SN_MR_MC     = 0x20, /*!< UDP + MULTI: IGMP version, 0 = v2, 1 = v1 */
    ZE_W5500_SN_MR_BCASTB = 0x40, /*!< UDP: block broadcast */
    ZE_W5500_SN_MR_MULTI  = 0x80, /*!< UDP: multicast enable */
} ze_w5500_sn_mr_t;

/** @brief  Sn_CR commands, the register returns to 0x00 when the command is accepted */
typedef enum e_ze_w5500_sn_cr {
    ZE_W5500_SN_CR_OPEN      = 0x01,
    ZE_W5500_SN_CR_LISTEN    = 0x02,
    ZE_W5500_SN_CR_CONNECT   = 0x04,
    ZE_W5500_SN_CR_DISCON    = 0x08,
    ZE_W5500_SN_CR_CLOSE     = 0x10,
    ZE_W5500_SN_CR_SEND      = 0x20,
    ZE_W5500_SN_CR_SEND_MAC  = 0x21,
    ZE_W5500_SN_CR_SEND_KEEP = 0x22,
    ZE_W5500_SN_CR_RECV      = 0x40,
} ze_w5500_sn_cr_t;

/** @brief  Sn_IR / Sn_IMR bits, write 1 to clear */
typedef enum e_ze_w5500_sn_ir_bit {
    ZE_W5500_SN_IR_CON     = 0x01,
    ZE_W5500_SN_IR_DISCON  = 0x02,
    ZE_W5500_SN_IR_RECV    = 0x04,
    ZE_W5500_SN_IR_TIMEOUT = 0x08,
    ZE_W5500_SN_IR_SEND_OK = 0x10,
} ze_w5500_sn_ir_bit_t;

/** @brief  Sn_SR values: UDP and the main TCP states (transient TCP states not listed) */
typedef enum e_ze_w5500_sn_sr {
    ZE_W5500_SOCK_CLOSED      = 0x00,
    ZE_W5500_SOCK_INIT        = 0x13,
    ZE_W5500_SOCK_LISTEN      = 0x14,
    ZE_W5500_SOCK_ESTABLISHED = 0x17,
    ZE_W5500_SOCK_CLOSE_WAIT  = 0x1C,
    ZE_W5500_SOCK_UDP         = 0x22,
    ZE_W5500_SOCK_MACRAW      = 0x42,
} ze_w5500_sn_sr_t;

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_FOOTER

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __ETH_W5500_W5500_REGS_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/