/********************************************************************************************************************************
 * @file W5500_Regs.h
 * @ingroup ZonalECU_FWv2
 * @brief Register map, block select bits, and hardware command definitions for the W5500 Ethernet controller
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __ETH_W5500_B_W5500_REGS_H__
#define __ETH_W5500_B_W5500_REGS_H__

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include "Common/Base/All.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_HEADER

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_W5500_CHIP_VERSION       (0x04U) /*!< Expected W5500 silicon revision read from VERSIONR (0x0039) */
#define ZE_W5500_SOCKET_COUNT       (8U)    /*!< Total number of hardware sockets on W5500 (Socket 0..7) */
#define ZE_W5500_TOTAL_RX_BUF_KB    (16U)   /*!< Total shared W5500 RX buffer across all 8 sockets (16 KB) */
#define ZE_W5500_TOTAL_TX_BUF_KB    (16U)   /*!< Total shared W5500 TX buffer across all 8 sockets (16 KB) */
#define ZE_W5500_TOTAL_RX_BUF_KB    (16U)   /*!< Total shared W5500 RX buffer across all 8 sockets (16 KB) */
#define ZE_W5500_TOTAL_TX_BUF_KB    (16U)   /*!< Total shared W5500 TX buffer across all 8 sockets (16 KB) */

#define ZE_W5500_CTRL_BSB_SHIFT     (3U)    /*!< Control phase bit position for Block Select Bits [7:3] */
#define ZE_W5500_CTRL_BSB_MASK      (0x1FU) /*!< 5-bit mask for Block Select Bits */
#define ZE_W5500_CTRL_RW_SHIFT      (2U)    /*!< Control phase bit position for Read/Write bit [2] */
#define ZE_W5500_CTRL_RW_MASK       (0x01U) /*!< 1-bit mask for Read/Write bit */
#define ZE_W5500_CTRL_OM_MASK       (0x03U) /*!< 2-bit mask for SPI Operation Mode [1:0] */

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief W5500 SPI Control Phase Read/Write bit (RWB) */
typedef enum ze_w5500_rw_e {
    ZE_W5500_RW_READ  = 0U, /*!< Read access */
    ZE_W5500_RW_WRITE = 1U, /*!< Write access */
} ze_w5500_rw_t;

/** @brief W5500 SPI Control Phase Operation Mode bits (OM[1:0]) */
typedef enum ze_w5500_om_e {
    ZE_W5500_OM_VDM  = 0U, /*!< Variable Data Length Mode (controlled by SCS) */
    ZE_W5500_OM_FDM1 = 1U, /*!< Fixed Data Length Mode: 1 byte */
    ZE_W5500_OM_FDM2 = 2U, /*!< Fixed Data Length Mode: 2 bytes */
    ZE_W5500_OM_FDM4 = 3U, /*!< Fixed Data Length Mode: 4 bytes */
} ze_w5500_om_t;

/** @brief W5500 SPI Control Phase Block Select Bits (BSB[4:0]) */
typedef enum ze_w5500_bsb_e {
    ZE_W5500_BSB_COMMON_REG = 0x00U, /*!< Common Register block */

    /* Socket 0 blocks */

    ZE_W5500_BSB_S0_REG     = 0x01U, /*!< Socket 0 Register block */
    ZE_W5500_BSB_S0_TX_BUF  = 0x02U, /*!< Socket 0 TX Buffer block */
    ZE_W5500_BSB_S0_RX_BUF  = 0x03U, /*!< Socket 0 RX Buffer block */

    /* Socket 1 blocks */

    ZE_W5500_BSB_S1_REG     = 0x05U, /*!< Socket 1 Register block */
    ZE_W5500_BSB_S1_TX_BUF  = 0x06U, /*!< Socket 1 TX Buffer block */
    ZE_W5500_BSB_S1_RX_BUF  = 0x07U, /*!< Socket 1 RX Buffer block */

    /* Socket 2 blocks */

    ZE_W5500_BSB_S2_REG     = 0x09U, /*!< Socket 2 Register block */
    ZE_W5500_BSB_S2_TX_BUF  = 0x0AU, /*!< Socket 2 TX Buffer block */
    ZE_W5500_BSB_S2_RX_BUF  = 0x0BU, /*!< Socket 2 RX Buffer block */

    /* Socket 3 blocks */

    ZE_W5500_BSB_S3_REG     = 0x0DU, /*!< Socket 3 Register block */
    ZE_W5500_BSB_S3_TX_BUF  = 0x0EU, /*!< Socket 3 TX Buffer block */
    ZE_W5500_BSB_S3_RX_BUF  = 0x0FU, /*!< Socket 3 RX Buffer block */

    /* Socket 4 blocks */

    ZE_W5500_BSB_S4_REG     = 0x11U, /*!< Socket 4 Register block */
    ZE_W5500_BSB_S4_TX_BUF  = 0x12U, /*!< Socket 4 TX Buffer block */
    ZE_W5500_BSB_S4_RX_BUF  = 0x13U, /*!< Socket 4 RX Buffer block */

    /* Socket 5 blocks */

    ZE_W5500_BSB_S5_REG     = 0x15U, /*!< Socket 5 Register block */
    ZE_W5500_BSB_S5_TX_BUF  = 0x16U, /*!< Socket 5 TX Buffer block */
    ZE_W5500_BSB_S5_RX_BUF  = 0x17U, /*!< Socket 5 RX Buffer block */

    /* Socket 6 blocks */

    ZE_W5500_BSB_S6_REG     = 0x19U, /*!< Socket 6 Register block */
    ZE_W5500_BSB_S6_TX_BUF  = 0x1AU, /*!< Socket 6 TX Buffer block */
    ZE_W5500_BSB_S6_RX_BUF  = 0x1BU, /*!< Socket 6 RX Buffer block */

    /* Socket 7 blocks */

    ZE_W5500_BSB_S7_REG     = 0x1DU, /*!< Socket 7 Register block */
    ZE_W5500_BSB_S7_TX_BUF  = 0x1EU, /*!< Socket 7 TX Buffer block */
    ZE_W5500_BSB_S7_RX_BUF  = 0x1FU, /*!< Socket 7 RX Buffer block */
} ze_w5500_bsb_t;

/** @brief W5500 Common Register 16-bit offset addresses (BSB = 0x00) */
typedef enum ze_w5500_common_reg_e {
    ZE_W5500_REG_MR        = 0x0000U, /*!< Mode Register */
    ZE_W5500_REG_GAR0      = 0x0001U, /*!< Gateway IPv4 Address byte 0 */
    ZE_W5500_REG_GAR1      = 0x0002U, /*!< Gateway IPv4 Address byte 1 */
    ZE_W5500_REG_GAR2      = 0x0003U, /*!< Gateway IPv4 Address byte 2 */
    ZE_W5500_REG_GAR3      = 0x0004U, /*!< Gateway IPv4 Address byte 3 */
    ZE_W5500_REG_SUBR0     = 0x0005U, /*!< Subnet Mask Address byte 0 */
    ZE_W5500_REG_SUBR1     = 0x0006U, /*!< Subnet Mask Address byte 1 */
    ZE_W5500_REG_SUBR2     = 0x0007U, /*!< Subnet Mask Address byte 2 */
    ZE_W5500_REG_SUBR3     = 0x0008U, /*!< Subnet Mask Address byte 3 */
    ZE_W5500_REG_SHAR0     = 0x0009U, /*!< Source Hardware (MAC) Address byte 0 */
    ZE_W5500_REG_SHAR1     = 0x000AU, /*!< Source Hardware (MAC) Address byte 1 */
    ZE_W5500_REG_SHAR2     = 0x000BU, /*!< Source Hardware (MAC) Address byte 2 */
    ZE_W5500_REG_SHAR3     = 0x000CU, /*!< Source Hardware (MAC) Address byte 3 */
    ZE_W5500_REG_SHAR4     = 0x000DU, /*!< Source Hardware (MAC) Address byte 4 */
    ZE_W5500_REG_SHAR5     = 0x000EU, /*!< Source Hardware (MAC) Address byte 5 */
    ZE_W5500_REG_SIPR0     = 0x000FU, /*!< Source IPv4 Address byte 0 */
    ZE_W5500_REG_SIPR1     = 0x0010U, /*!< Source IPv4 Address byte 1 */
    ZE_W5500_REG_SIPR2     = 0x0011U, /*!< Source IPv4 Address byte 2 */
    ZE_W5500_REG_SIPR3     = 0x0012U, /*!< Source IPv4 Address byte 3 */
    ZE_W5500_REG_INTLEVEL0 = 0x0013U, /*!< Interrupt Low Level Timer high byte */
    ZE_W5500_REG_INTLEVEL1 = 0x0014U, /*!< Interrupt Low Level Timer low byte */
    ZE_W5500_REG_IR        = 0x0015U, /*!< Common Interrupt Register */
    ZE_W5500_REG_IMR       = 0x0016U, /*!< Common Interrupt Mask Register */
    ZE_W5500_REG_SIR       = 0x0017U, /*!< Socket Interrupt Register */
    ZE_W5500_REG_SIMR      = 0x0018U, /*!< Socket Interrupt Mask Register */
    ZE_W5500_REG_RTR0      = 0x0019U, /*!< Retry Time high byte */
    ZE_W5500_REG_RTR1      = 0x001AU, /*!< Retry Time low byte */
    ZE_W5500_REG_RCR       = 0x001BU, /*!< Retry Count Register */
    ZE_W5500_REG_PTIMER    = 0x001CU, /*!< PPP LCP Request Timer */
    ZE_W5500_REG_PMAGIC    = 0x001DU, /*!< PPP LCP Magic Number */
    ZE_W5500_REG_PHAR0     = 0x001EU, /*!< PPP Destination MAC Address byte 0 */
    ZE_W5500_REG_PHAR1     = 0x001FU, /*!< PPP Destination MAC Address byte 1 */
    ZE_W5500_REG_PHAR2     = 0x0020U, /*!< PPP Destination MAC Address byte 2 */
    ZE_W5500_REG_PHAR3     = 0x0021U, /*!< PPP Destination MAC Address byte 3 */
    ZE_W5500_REG_PHAR4     = 0x0022U, /*!< PPP Destination MAC Address byte 4 */
    ZE_W5500_REG_PHAR5     = 0x0023U, /*!< PPP Destination MAC Address byte 5 */
    ZE_W5500_REG_PSID0     = 0x0024U, /*!< PPP Session ID high byte */
    ZE_W5500_REG_PSID1     = 0x0025U, /*!< PPP Session ID low byte */
    ZE_W5500_REG_PMRU0     = 0x0026U, /*!< PPP Maximum Receive Unit high byte */
    ZE_W5500_REG_PMRU1     = 0x0027U, /*!< PPP Maximum Receive Unit low byte */
    ZE_W5500_REG_UIPR0     = 0x0028U, /*!< Unreachable IPv4 Address byte 0 */
    ZE_W5500_REG_UIPR1     = 0x0029U, /*!< Unreachable IPv4 Address byte 1 */
    ZE_W5500_REG_UIPR2     = 0x002AU, /*!< Unreachable IPv4 Address byte 2 */
    ZE_W5500_REG_UIPR3     = 0x002BU, /*!< Unreachable IPv4 Address byte 3 */
    ZE_W5500_REG_UPORTR0   = 0x002CU, /*!< Unreachable Port high byte */
    ZE_W5500_REG_UPORTR1   = 0x002DU, /*!< Unreachable Port low byte */
    ZE_W5500_REG_PHYCFGR   = 0x002EU, /*!< PHY Configuration Register */
    ZE_W5500_REG_VERSIONR  = 0x0039U, /*!< Chip Version Register (always 0x04) */
} ze_w5500_common_reg_t;

/** @brief W5500 Socket n Register 16-bit offset addresses */
typedef enum ze_w5500_sock_reg_e {
    ZE_W5500_SN_MR         = 0x0000U, /*!< Socket n Mode */
    ZE_W5500_SN_CR         = 0x0001U, /*!< Socket n Command */
    ZE_W5500_SN_IR         = 0x0002U, /*!< Socket n Interrupt */
    ZE_W5500_SN_SR         = 0x0003U, /*!< Socket n Status */
    ZE_W5500_SN_PORT0      = 0x0004U, /*!< Socket n Source Port high byte */
    ZE_W5500_SN_PORT1      = 0x0005U, /*!< Socket n Source Port low byte */
    ZE_W5500_SN_DHAR0      = 0x0006U, /*!< Socket n Destination MAC byte 0 */
    ZE_W5500_SN_DHAR1      = 0x0007U, /*!< Socket n Destination MAC byte 1 */
    ZE_W5500_SN_DHAR2      = 0x0008U, /*!< Socket n Destination MAC byte 2 */
    ZE_W5500_SN_DHAR3      = 0x0009U, /*!< Socket n Destination MAC byte 3 */
    ZE_W5500_SN_DHAR4      = 0x000AU, /*!< Socket n Destination MAC byte 4 */
    ZE_W5500_SN_DHAR5      = 0x000BU, /*!< Socket n Destination MAC byte 5 */
    ZE_W5500_SN_DIPR0      = 0x000CU, /*!< Socket n Destination IPv4 byte 0 */
    ZE_W5500_SN_DIPR1      = 0x000DU, /*!< Socket n Destination IPv4 byte 1 */
    ZE_W5500_SN_DIPR2      = 0x000EU, /*!< Socket n Destination IPv4 byte 2 */
    ZE_W5500_SN_DIPR3      = 0x000FU, /*!< Socket n Destination IPv4 byte 3 */
    ZE_W5500_SN_DPORT0     = 0x0010U, /*!< Socket n Destination Port high byte */
    ZE_W5500_SN_DPORT1     = 0x0011U, /*!< Socket n Destination Port low byte */
    ZE_W5500_SN_MSSR0      = 0x0012U, /*!< Socket n Maximum Segment Size high byte */
    ZE_W5500_SN_MSSR1      = 0x0013U, /*!< Socket n Maximum Segment Size low byte */
    ZE_W5500_SN_TOS        = 0x0015U, /*!< Socket n IP Type of Service */
    ZE_W5500_SN_TTL        = 0x0016U, /*!< Socket n IP Time to Live */
    ZE_W5500_SN_RXBUF_SIZE = 0x001EU, /*!< Socket n Receive Buffer Size (KB) */
    ZE_W5500_SN_TXBUF_SIZE = 0x001FU, /*!< Socket n Transmit Buffer Size (KB) */
    ZE_W5500_SN_TX_FSR0    = 0x0020U, /*!< Socket n TX Free Size high byte */
    ZE_W5500_SN_TX_FSR1    = 0x0021U, /*!< Socket n TX Free Size low byte */
    ZE_W5500_SN_TX_RD0     = 0x0022U, /*!< Socket n TX Read Pointer high byte */
    ZE_W5500_SN_TX_RD1     = 0x0023U, /*!< Socket n TX Read Pointer low byte */
    ZE_W5500_SN_TX_WR0     = 0x0024U, /*!< Socket n TX Write Pointer high byte */
    ZE_W5500_SN_TX_WR1     = 0x0025U, /*!< Socket n TX Write Pointer low byte */
    ZE_W5500_SN_RX_RSR0    = 0x0026U, /*!< Socket n RX Received Size high byte */
    ZE_W5500_SN_RX_RSR1    = 0x0027U, /*!< Socket n RX Received Size low byte */
    ZE_W5500_SN_RX_RD0     = 0x0028U, /*!< Socket n RX Read Pointer high byte */
    ZE_W5500_SN_RX_RD1     = 0x0029U, /*!< Socket n RX Read Pointer low byte */
    ZE_W5500_SN_RX_WR0     = 0x002AU, /*!< Socket n RX Write Pointer high byte */
    ZE_W5500_SN_RX_WR1     = 0x002BU, /*!< Socket n RX Write Pointer low byte */
    ZE_W5500_SN_IMR        = 0x002CU, /*!< Socket n Interrupt Mask */
    ZE_W5500_SN_FRAG0      = 0x002DU, /*!< Socket n Fragment Offset high byte */
    ZE_W5500_SN_FRAG1      = 0x002EU, /*!< Socket n Fragment Offset low byte */
    ZE_W5500_SN_KPALVTR    = 0x002FU, /*!< Socket n Keep-Alive Timer (5s units) */
} ze_w5500_sock_reg_t;

/** @brief W5500 Common Mode Register (MR) bit flags */
typedef enum ze_w5500_mr_bit_e {
    ZE_W5500_MR_FARP  = (1U << 1), /*!< Force ARP mode */
    ZE_W5500_MR_PPPOE = (1U << 3), /*!< PPPoE mode enable */
    ZE_W5500_MR_PB    = (1U << 4), /*!< Ping block mode (ignore ICMP echo) */
    ZE_W5500_MR_WOL   = (1U << 5), /*!< Wake on LAN enable */
    ZE_W5500_MR_RST   = (1U << 7), /*!< Software reset (auto-cleared by hardware) */
} ze_w5500_mr_bit_t;

/** @brief W5500 PHY Configuration Register (PHYCFGR) bit flags */
typedef enum ze_w5500_phy_bit_e {
    ZE_W5500_PHY_LNK_UP   = (1U << 0), /*!< Link status (1: Up, 0: Down) */
    ZE_W5500_PHY_SPD_100M = (1U << 1), /*!< Speed status (1: 100 Mbps, 0: 10 Mbps) */
    ZE_W5500_PHY_DPX_FULL = (1U << 2), /*!< Duplex status (1: Full, 0: Half) */
    ZE_W5500_PHY_OPMD     = (1U << 6), /*!< Configure PHY with OPMDC bits */
    ZE_W5500_PHY_RST      = (1U << 7), /*!< PHY reset (0: Reset, 1: Normal operation) */
} ze_w5500_phy_bit_t;

/** @brief W5500 Socket Mode Register (Sn_MR) protocol codes (bits [3:0]) */
typedef enum ze_w5500_sock_mode_e {
    ZE_W5500_SN_MR_CLOSE  = 0x00U, /*!< Closed */
    ZE_W5500_SN_MR_TCP    = 0x01U, /*!< TCP mode */
    ZE_W5500_SN_MR_UDP    = 0x02U, /*!< UDP mode */
    ZE_W5500_SN_MR_MACRAW = 0x04U, /*!< MACRAW mode (Socket 0 only) */
} ze_w5500_sock_mode_t;

/** @brief W5500 Socket Mode Register (Sn_MR) option flags (bits [7:4]) */
typedef enum ze_w5500_sock_mr_flag_e {
    ZE_W5500_SN_MR_FLAG_NONE   = 0x00U,     /*!< No optional flags */
    ZE_W5500_SN_MR_FLAG_UCASTB = (1U << 4), /*!< Unicast blocking in UDP multicast mode */
    ZE_W5500_SN_MR_FLAG_ND_MC  = (1U << 5), /*!< No Delayed ACK (TCP) or IGMP version (UDP) */
    ZE_W5500_SN_MR_FLAG_BCASTB = (1U << 6), /*!< Broadcast blocking in MACRAW/UDP mode */
    ZE_W5500_SN_MR_FLAG_MULTI  = (1U << 7), /*!< Multicast enable in UDP mode / MAC filter in MACRAW */
} ze_w5500_sock_mr_flag_t;

/** @brief W5500 Socket RX/TX buffer size options in KB (Sn_RXBUF_SIZE / Sn_TXBUF_SIZE) */
typedef enum ze_w5500_buf_size_e {
    ZE_W5500_BUF_0KB  = 0U,  /*!< 0 KB buffer */
    ZE_W5500_BUF_1KB  = 1U,  /*!< 1 KB buffer */
    ZE_W5500_BUF_2KB  = 2U,  /*!< 2 KB buffer (hardware default) */
    ZE_W5500_BUF_4KB  = 4U,  /*!< 4 KB buffer */
    ZE_W5500_BUF_8KB  = 8U,  /*!< 8 KB buffer */
    ZE_W5500_BUF_16KB = 16U, /*!< 16 KB buffer */
} ze_w5500_buf_size_t;

/** @brief W5500 Socket Command Register (Sn_CR) command codes */
typedef enum ze_w5500_sock_cmd_e {
    ZE_W5500_SN_CR_NONE      = 0x00U, /*!< Command completed / idle */
    ZE_W5500_SN_CR_OPEN      = 0x01U, /*!< Initialize and open socket */
    ZE_W5500_SN_CR_LISTEN    = 0x02U, /*!< Wait for TCP peer connection */
    ZE_W5500_SN_CR_CONNECT   = 0x04U, /*!< Initiate TCP connection to peer */
    ZE_W5500_SN_CR_DISCON    = 0x08U, /*!< Disconnect TCP connection */
    ZE_W5500_SN_CR_CLOSE     = 0x10U, /*!< Close socket */
    ZE_W5500_SN_CR_SEND      = 0x20U, /*!< Transmit data in TX buffer */
    ZE_W5500_SN_CR_SEND_MAC  = 0x21U, /*!< Transmit UDP data using explicit destination MAC */
    ZE_W5500_SN_CR_SEND_KEEP = 0x22U, /*!< Transmit TCP keep-alive probe */
    ZE_W5500_SN_CR_RECV      = 0x40U, /*!< Commit updated Sn_RX_RD pointer to hardware */
} ze_w5500_sock_cmd_t;

/** @brief W5500 Socket Status Register (Sn_SR) state codes */
typedef enum ze_w5500_sock_status_e {
    ZE_W5500_SN_SR_CLOSED      = 0x00U, /*!< Socket is closed */
    ZE_W5500_SN_SR_INIT        = 0x13U, /*!< Socket opened in TCP mode */
    ZE_W5500_SN_SR_LISTEN      = 0x14U, /*!< Socket listening in TCP server mode */
    ZE_W5500_SN_SR_ESTABLISHED = 0x17U, /*!< TCP connection established */
    ZE_W5500_SN_SR_CLOSE_WAIT  = 0x1CU, /*!< Peer initiated disconnect */
    ZE_W5500_SN_SR_UDP         = 0x22U, /*!< Socket opened in UDP mode */
    ZE_W5500_SN_SR_MACRAW      = 0x42U, /*!< Socket 0 opened in MACRAW mode */
} ze_w5500_sock_status_t;

/** @brief W5500 Socket Interrupt Register (Sn_IR) bit flags */
typedef enum ze_w5500_sock_ir_e {
    ZE_W5500_SN_IR_CON     = (1U << 0), /*!< Peer connected */
    ZE_W5500_SN_IR_DISCON  = (1U << 1), /*!< Peer disconnected */
    ZE_W5500_SN_IR_RECV    = (1U << 2), /*!< Data received in RX buffer */
    ZE_W5500_SN_IR_TIMEOUT = (1U << 3), /*!< ARP or TCP timeout occurred */
    ZE_W5500_SN_IR_SEND_OK = (1U << 4), /*!< SEND command completed */
} ze_w5500_sock_ir_t;

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED VARIABLES **************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Compute the W5500 Register Block Select Bits for a given socket index (0..7)
 *  @param   sock_num Socket index (0 to 7)
 *  @return  ze_w5500_bsb_t Register block selector for the specified socket */
static inline ze_w5500_bsb_t ZE_W5500_BsbSocketReg(in uint8_t sock_num) {
    /* Map socket index n to BSB = (n * 4) + 1 */
    return (ze_w5500_bsb_t)(((uint32_t)(sock_num & 0x07U) << 2U) + 1U);
}

/** @brief   Compute the W5500 TX Buffer Block Select Bits for a given socket index (0..7)
 *  @param   sock_num Socket index (0 to 7)
 *  @return  ze_w5500_bsb_t TX buffer block selector for the specified socket */
static inline ze_w5500_bsb_t ZE_W5500_BsbSocketTx(in uint8_t sock_num) {
    /* Map socket index n to BSB = (n * 4) + 2 */
    return (ze_w5500_bsb_t)(((uint32_t)(sock_num & 0x07U) << 2U) + 2U);
}

/** @brief   Compute the W5500 RX Buffer Block Select Bits for a given socket index (0..7)
 *  @param   sock_num Socket index (0 to 7)
 *  @return  ze_w5500_bsb_t RX buffer block selector for the specified socket */
static inline ze_w5500_bsb_t ZE_W5500_BsbSocketRx(in uint8_t sock_num) {
    /* Map socket index n to BSB = (n * 4) + 3 */
    return (ze_w5500_bsb_t)(((uint32_t)(sock_num & 0x07U) << 2U) + 3U);
}

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_FOOTER

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __ETH_W5500_B_W5500_REGS_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/