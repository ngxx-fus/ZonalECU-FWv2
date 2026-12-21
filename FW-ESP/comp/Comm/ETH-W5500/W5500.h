/********************************************************************************************************************************
 * @file W5500.h
 * @ingroup W5500
 * @brief Header file for [[ETH-W5500]] driver
 * @details
 *      Layering: W5500 -> ESP-SPI (register access) + ESP-GPIO (RSTn, INTn). No ESP-IDF call outside these two.
 *      Addresses (IPv4, gateway, subnet mask, MAC) are byte arrays in network order, e.g. {192, 168, 1, 21}.
 *      The INTn callback runs in ISR context: it must only notify a task, the task then calls ZE_W5500_StatusRead().
 *      INTn (active low) stays low while IR != 0 or SIR != 0 (W5500 Datasheet 4.1). With a falling-edge interrupt
 *      the task must keep reading and clearing until IR == 0 and SIR == 0, or a second event is missed (no new
 *      edge while INTn is already low).
 *      ESP-SPI locks one frame only. A UDP send or receive is a sequence of about 8 frames (pointer read, buffer
 *      write, pointer update, command), so all W5500 calls must come from ONE task (e.g. the INTn worker task),
 *      or the caller adds its own lock around them.
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __ETH_W5500_W5500_H__
#define __ETH_W5500_W5500_H__

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdint.h>

#include "sdkconfig.h"

#include "Common/Base/All.h"
#include "Common/Error/All.h"
#include "Comm/ESP-SPI/All.h"
#include "W5500_Regs.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_HEADER

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_W5500_SOCK_NUM           (8U)
#define ZE_W5500_MAC_SIZE           (6U)
#define ZE_W5500_IPV4_SIZE          (4U)
#define ZE_W5500_BUF_TOTAL_KB       (16U)           /*!< TX and RX each: sum of all socket sizes must not exceed this */
#define ZE_W5500_VERSION            (0x04U)         /*!< VERSIONR always reads 0x04 */
#define ZE_W5500_RST_LOW_US         (500U)          /*!< RSTn low time, at least 500 us */
#define ZE_W5500_PLL_LOCK_US        (1000U)         /*!< RSTn high to PLL lock, at most 1 ms (Reset Cycle Time, 5.5) */
#define ZE_W5500_PLL_CLK_HZ         (150000000U)    /*!< Internal PLL_CLK, base of INTLEVEL */
#define ZE_W5500_UDP_HDR_SIZE       (8U)            /*!< RX buffer header per UDP packet: IP (4) + port (2) + length (2) */
#define ZE_W5500_UDP_MAX_SIZE       (1472U)         /*!< Largest UDP payload in one 1500-byte Ethernet frame (no IP fragment) */
#define ZE_W5500_MCAST_IP_MIN       (224U)          /*!< First byte of an IPv4 multicast group: 224..239 (RFC 5771) */
#define ZE_W5500_MCAST_IP_MAX       (239U)

#ifndef ZE_W5500_CMD_TIMEOUT_US
    #define ZE_W5500_CMD_TIMEOUT_US     (1000U)         /*!< Wait for Sn_CR == 0 (command accepted) and Sn_SR change */
#endif

/* SEND timeout: wait for Sn_IR SEND_OK / TIMEOUT after SEND. Must exceed ARPTO = RTR x 0.1 ms x (RCR + 1)
 * (Datasheet 4.1 RCR), 1.8 s with the reset values RTR = 2000, RCR = 8. Lower RTR / RCR to fail faster. */
#ifndef ZE_W5500_SEND_TIMEOUT_US
    #define ZE_W5500_SEND_TIMEOUT_US    (2000000U)
#endif

/* Board wiring, default values for ze_w5500_cfg_t (SPI host = SPI2_HOST on both chips) */
#ifdef CONFIG_IDF_TARGET_ESP32
    #define ZE_W5500_PIN_MISO                                                                                                        \
        (12) /*!< HSPI IO_MUX Q. GPIO12 is a strapping pin (MTDI, flash voltage): keep it low at boot */
    #define ZE_W5500_PIN_MOSI           (13)            /*!< HSPI IO_MUX D */
    #define ZE_W5500_PIN_SCLK           (14)            /*!< HSPI IO_MUX CLK */
    #define ZE_W5500_PIN_CS             (15)            /*!< HSPI IO_MUX CS0 */
    #define ZE_W5500_PIN_INT            (26)
    #define ZE_W5500_PIN_RST            (27)
#else
    #define ZE_W5500_PIN_MISO           (13)            /*!< FSPI IO_MUX Q */
    #define ZE_W5500_PIN_MOSI           (11)            /*!< FSPI IO_MUX D */
    #define ZE_W5500_PIN_SCLK           (12)            /*!< FSPI IO_MUX CLK */
    #define ZE_W5500_PIN_CS             (10)            /*!< FSPI IO_MUX CS0 */
    #define ZE_W5500_PIN_INT            (ZE_SPI_PIN_NC) /*!< @todo ESP32-S3 board wiring not decided */
    #define ZE_W5500_PIN_RST            (ZE_SPI_PIN_NC) /*!< @todo ESP32-S3 board wiring not decided */
#endif

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief  W5500 specific error codes */
typedef enum e_ze_w5500_err {
    ZE_W5500_ERR_VERSION  = ZE_ERR_BASE_W5500 + 1, /*!< VERSIONR != ZE_W5500_VERSION: no chip or SPI wiring */
    ZE_W5500_ERR_LINK     = ZE_ERR_BASE_W5500 + 2, /*!< PHY link down */
    ZE_W5500_ERR_BUF_SIZE = ZE_ERR_BASE_W5500 + 3, /*!< Socket buffer sizes invalid or sum > 16 KB */
    ZE_W5500_ERR_SOCK     = ZE_ERR_BASE_W5500 + 4, /*!< Socket index out of range or socket has no buffer */
} ze_w5500_err_t;

/** @brief  Driver state */
typedef enum e_ze_w5500_state {
    ZE_W5500_STATE_CLOSED = 0,
    ZE_W5500_STATE_OPENED = 1,
} ze_w5500_state_t;

/** @brief   INTn callback, called in ISR context
 *  @param   p_ctx cfg.p_irq_ctx */
typedef void (*ze_w5500_irq_cb_t)(void *p_ctx);

/** @brief  Configuration passed to ZE_W5500_Open() */
typedef struct st_ze_w5500_cfg {
    ze_spi_cfg_t      spi;                             /*!< addr_bits must be ZE_W5500_SPI_ADDR_BITS */
    ze_w5500_irq_cb_t irq_cb;                          /*!< NULL = polling only */
    void rw_ptr       p_irq_ctx;
    uint8_t           mac         [ZE_W5500_MAC_SIZE];
    uint8_t           ipv4        [ZE_W5500_IPV4_SIZE];
    uint8_t           gateway     [ZE_W5500_IPV4_SIZE];
    uint8_t           subnet_mask [ZE_W5500_IPV4_SIZE];
    uint8_t           sock_tx_kb  [ZE_W5500_SOCK_NUM]; /*!< 0, 1, 2, 4, 8 or 16 */
    uint8_t           sock_rx_kb  [ZE_W5500_SOCK_NUM]; /*!< 0, 1, 2, 4, 8 or 16 */
    uint16_t          int_level;                       /*!< INTLEVEL, 0 = assert INTn at once */
    uint8_t           ir_mask;                         /*!< IMR, ze_w5500_ir_bit_t (e.g. CONFLICT | UNREACH) */
    uint8_t           sn_imr;                          /*!< Sn_IMR, keep RECV | SEND_OK | TIMEOUT: a 0 bit also keeps Sn_IR at 0 */
    uint8_t           is_phy_forced;                   /*!< 0 = PHY mode from PMODE pins, 1 = use phy_opmdc */
    uint8_t           phy_opmdc;                       /*!< ze_w5500_opmdc_t, used when is_phy_forced = 1 */
    int8_t            pin_rst;
    int8_t            pin_int;
} ze_w5500_cfg_t;

/** @brief  Snapshot returned by ZE_W5500_StatusRead() */
typedef struct st_ze_w5500_status {
    uint8_t version;
    uint8_t phycfgr; /*!< Raw PHYCFGR, see ze_w5500_phycfgr_bit_t */
    uint8_t ir;      /*!< Raw IR, see ze_w5500_ir_bit_t */
    uint8_t sir;     /*!< Bit n = socket n has an interrupt pending */
    uint8_t is_link_up;
    uint8_t is_100m;
    uint8_t is_full_duplex;
} ze_w5500_status_t;

/** @brief  Runtime control block */
typedef struct st_ze_w5500_ctrl {
    ze_w5500_cfg_t const rw_ptr p_cfg; /*!< Must stay valid while opened */
    ze_spi_ctrl_t               spi;
    uint8_t                     state; /*!< ze_w5500_state_t */
} ze_w5500_ctrl_t;

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Bring the W5500 up: GPIO, SPI, hardware reset, version check, network and socket buffer setup, INTn
 *  @param   p_ctrl Control block, must be in ZE_W5500_STATE_CLOSED
 *  @param   p_cfg  Configuration, kept by pointer
 *  @retval  ZE_OK                 Chip ready (link may still be down, see ZE_W5500_StatusRead())
 *  @retval  ZE_ERR_INVALID_ARG    NULL pointer or invalid configuration
 *  @retval  ZE_ERR_ALREADY_OPENED p_ctrl is already opened
 *  @retval  ZE_W5500_ERR_VERSION  VERSIONR mismatch
 *  @retval  ZE_W5500_ERR_BUF_SIZE Socket buffer sizes invalid */
ze_err_t ZE_W5500_Open(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in ze_w5500_cfg_t ro_ptr p_cfg);

/** @brief   Detach the INTn ISR, mask the chip interrupts, close all sockets, hold RSTn low, close SPI
 *  @details Every step runs even if one fails, and the driver ends CLOSED so Open can retry. RSTn stays driven LOW
 *           (the pin has an internal pull-up: releasing it would start the chip again), INTn stays an input.
 *  @param   p_ctrl Control block
 *  @retval  ZE_OK             Closed
 *  @retval  ZE_ERR_NOT_OPENED p_ctrl is not opened
 *  @retval  other             First error of a step (the driver is closed anyway) */
ze_err_t ZE_W5500_Close(inout ze_w5500_ctrl_t rw_ptr p_ctrl);

/** @brief   Read VERSIONR, PHYCFGR, IR and SIR over SPI
 *  @note    Read only: IR bits are cleared by writing 1 to IR, SIR bits by clearing the matching Sn_IR.
 *  @warning Task context only (SPI takes a mutex), never from the INTn callback.
 *  @param   p_ctrl   Control block
 *  @param   p_status Snapshot
 *  @retval  ZE_OK on success, or error code */
ze_err_t ZE_W5500_StatusRead(inout ze_w5500_ctrl_t rw_ptr p_ctrl, out ze_w5500_status_t rw_ptr p_status);

/* Network addresses (common registers) *****************************************************************************************/

ze_err_t ZE_W5500_IPv4Set          (inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t ro_ptr p_ipv4);
ze_err_t ZE_W5500_IPv4Get          (inout ze_w5500_ctrl_t rw_ptr p_ctrl, out uint8_t rw_ptr p_ipv4);
ze_err_t ZE_W5500_IPv4GWSet        (inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t ro_ptr p_gateway);
ze_err_t ZE_W5500_IPv4GWGet        (inout ze_w5500_ctrl_t rw_ptr p_ctrl, out uint8_t rw_ptr p_gateway);
ze_err_t ZE_W5500_IPv4SubNetMaskSet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t ro_ptr p_mask);
ze_err_t ZE_W5500_IPv4SubNetMaskGet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, out uint8_t rw_ptr p_mask);
ze_err_t ZE_W5500_MacSet           (inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t ro_ptr p_mac);
ze_err_t ZE_W5500_MacGet           (inout ze_w5500_ctrl_t rw_ptr p_ctrl, out uint8_t rw_ptr p_mac);

/* UDP port (socket registers) **************************************************************************************************/

/** @brief   Set / get the source port of one socket (Sn_PORT, 2 bytes, MSB at 0x0004)
 *  @note    Sn_PORT must be set before Sn_CR = OPEN. On an opened socket the new port is used only after
 *           CLOSE + OPEN. Only sockets with a non-zero buffer in cfg.sock_tx_kb / sock_rx_kb are usable.
 *  @param   p_ctrl   Control block
 *  @param   sock_idx Socket index 0..ZE_W5500_SOCK_NUM-1
 *  @param   port     Port in host order
 *  @retval  ZE_OK on success, ZE_W5500_ERR_SOCK, or error code */
ze_err_t ZE_W5500_IPv4UDPPortSet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, in uint16_t port);
ze_err_t ZE_W5500_IPv4UDPPortGet(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, out uint16_t rw_ptr p_port);

/* UDP data path (socket registers + socket TX / RX buffers) ********************************************************************/

/** @brief   Open one socket in UDP mode on a source port
 *  @param   p_ctrl   Control block
 *  @param   sock_idx Socket index with a non-zero buffer in cfg.sock_tx_kb / sock_rx_kb
 *  @param   port     Source port in host order
 *  @retval  ZE_OK on success, ZE_W5500_ERR_SOCK, ZE_ERR_TIMEOUT (Sn_SR never became SOCK_UDP), or error code */
ze_err_t ZE_W5500_UDPOpen(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, in uint16_t port);

/** @brief   Open one socket in UDP multicast mode and join a group (IGMPv2)
 *  @details Sn_DIPR / Sn_DPORT = group, Sn_DHAR = group MAC (01:00:5E + low 23 bits of the IP) are written before
 *           OPEN (Datasheet Sn_MR.MULTI), so OPEN sends the IGMP Join. Received group datagrams are read with
 *           ZE_W5500_UDPRecvFrom(). SEND to the group needs no ARP.
 *  @warning Send only to group_ip / port from this socket: ZE_W5500_UDPSendTo() rewrites Sn_DIPR / Sn_DPORT, and a
 *           unicast destination would replace the group the socket was opened with.
 *  @param   p_ctrl             Control block
 *  @param   sock_idx           Socket index with a non-zero buffer in cfg.sock_tx_kb / sock_rx_kb
 *  @param   port               Source port and group port in host order (e.g. SD_PORT 30490)
 *  @param   p_group_ip         Multicast group IPv4 224.0.0.0..239.255.255.255, network order
 *  @param   is_unicast_blocked 1 = Sn_MR.UCASTB: only group datagrams are received, 0 = unicast to port too
 *  @retval  ZE_OK              on success
 *  @retval  ZE_ERR_INVALID_ARG p_group_ip NULL or not multicast, or port 0
 *  @retval  ZE_W5500_ERR_SOCK  bad index or no buffer
 *  @retval  ZE_ERR_TIMEOUT     Sn_SR never became SOCK_UDP, or another error code */
ze_err_t ZE_W5500_UDPOpenMulticast(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, in uint16_t port,
                                   in uint8_t ro_ptr p_group_ip, in uint8_t is_unicast_blocked);

/** @brief   Close one socket
 *  @param   p_ctrl   Control block
 *  @param   sock_idx Socket index
 *  @retval  ZE_OK on success, ZE_W5500_ERR_SOCK, ZE_ERR_TIMEOUT, or error code */
ze_err_t ZE_W5500_UDPClose(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx);

/** @brief   Send one UDP datagram and wait until it is on the wire
 *  @param   p_ctrl   Control block
 *  @param   sock_idx Opened UDP socket
 *  @param   p_dst_ip Destination IPv4, network order
 *  @param   dst_port Destination port in host order
 *  @param   p_data   Payload, DMA capable (see ZE_SPI_BytesWrite)
 *  @param   len      1..ZE_W5500_UDP_MAX_SIZE, and <= socket TX buffer size
 *  @retval  ZE_OK                SEND_OK
 *  @retval  ZE_W5500_ERR_LINK    PHY link down, nothing sent
 *  @retval  ZE_ERR_INVALID_SIZE  len out of range
 *  @retval  ZE_ERR_INVALID_STATE Socket not opened in UDP mode (Sn_SR != SOCK_UDP)
 *  @retval  ZE_ERR_TIMEOUT       Sn_IR.TIMEOUT (ARP to p_dst_ip failed) or no free TX space */
ze_err_t ZE_W5500_UDPSendTo(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, in uint8_t ro_ptr p_dst_ip,
                            in uint16_t dst_port, in void ro_ptr p_data, in ze_size_t len);

/** @brief   Take ONE received UDP datagram out of the socket RX buffer
 *  @param   p_ctrl     Control block
 *  @param   sock_idx   Opened UDP socket
 *  @param   p_src_ip   Sender IPv4, network order (4 bytes)
 *  @param   p_src_port Sender port in host order
 *  @param   p_buf      Payload destination, DMA capable (see ZE_SPI_BytesRead)
 *  @param   buf_size   Size of p_buf
 *  @param   p_len      Payload length; 0 = no datagram waiting
 *  @retval  ZE_OK                p_len valid (may be 0)
 *  @retval  ZE_ERR_INVALID_SIZE  Datagram longer than buf_size: it is dropped (Sn_RX_RD still moved past it)
 *  @retval  ZE_ERR_INVALID_STATE RX buffer content inconsistent: close and reopen the socket */
ze_err_t ZE_W5500_UDPRecvFrom(inout ze_w5500_ctrl_t rw_ptr p_ctrl, in uint8_t sock_idx, out uint8_t rw_ptr p_src_ip,
                              out uint16_t rw_ptr p_src_port, out void rw_ptr p_buf, in ze_size_t buf_size,
                              out ze_size_t rw_ptr p_len);

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_FOOTER

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __ETH_W5500_W5500_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/