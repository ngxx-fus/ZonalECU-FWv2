/********************************************************************************************************************************
 * @file Eth_W5500.h
 * @ingroup ZonalECU_FWv2
 * @brief Low-level W5500 Ethernet controller driver interface over bare-metal ESP-SPI (CPU FIFO + GDMA)
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __ETH_W5500_H__
#define __ETH_W5500_H__

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include "Comm/ESP-SPI_b/SPI.h"
#include "Common/Atomic/All.h"
#include "Common/Base/All.h"
#include "Common/Error/All.h"
#include "W5500_Regs.h"

#if (ENABLED != ZE_SUPPORT_SPI_B_EN)
    #error "ETH-W5500_b requires ZE_SUPPORT_SPI_B_EN == ENABLED"
#endif
#if (ENABLED != ZE_SUPPORT_GPIO_EN)
    #error "ETH-W5500_b requires ZE_SUPPORT_GPIO_EN == ENABLED"
#endif
#if (ENABLED != ZE_SUPPORT_MEM_EN)
    #error "ETH-W5500_b requires ZE_SUPPORT_MEM_EN == ENABLED"
#endif
#if (ENABLED != ZE_SUPPORT_LOGGER_EN)
    #error "ETH-W5500_b requires ZE_SUPPORT_LOGGER_EN == ENABLED"
#endif

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_HEADER

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_W5500_HEADER_BYTES          (3U)      /*!< W5500 SPI frame header size (2B address + 1B control) */
#define ZE_W5500_MAX_PAYLOAD_BYTES     (1500U)   /*!< Maximum single SPI payload transfer size in bytes */
#define ZE_W5500_FRAME_BUF_BYTES       (1504U)   /*!< 4-byte aligned frame buffer size (3B header + 1500B payload + 1B pad) */
#define ZE_W5500_FRAME_BUF_WORDS       (376U)    /*!< Frame buffer size expressed in 32-bit words (1504 / 4) */

#define ZE_W5500_DEFAULT_TIMEOUT_MS    (100U)    /*!< Default SPI transaction timeout in milliseconds */
#define ZE_W5500_DEFAULT_LOCK_US       (100000U) /*!< Default mutex acquisition timeout in microseconds (100 ms) */
#define ZE_W5500_RESET_HOLD_US         (600U)    /*!< Hardware RST low pulse width (W5500 datasheet minimum: 500 us) */
#define ZE_W5500_PLL_LOCK_WAIT_MS      (50U)     /*!< Post-reset settle delay for internal PLL lock */

#define ZE_W5500_LOOPBACK_TX_BYTES     (2U)      /*!< Payload length for SPI loopback diagnostic */
#define ZE_W5500_LOOPBACK_RX_BYTES     (5U)      /*!< Total SPI frame length (3B header + 2B payload) for loopback diagnostic */

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief 4-byte word-aligned DRAM buffer for W5500 SPI frames compatible with ESP32-S3 GDMA */
typedef union ze_w5500_frame_buf_un {
    uint32_t word [ZE_W5500_FRAME_BUF_WORDS]; /*!< Word view enforcing 4-byte memory alignment */
    uint8_t  byte [ZE_W5500_FRAME_BUF_BYTES]; /*!< Raw byte view for SPI header + payload framing */
} ze_w5500_frame_buf_t;

/** @brief W5500 driver configuration structure */
typedef struct ze_w5500_conf_st {
    ze_spi_conf_t spi_conf;        /*!< Underlying bare-metal SPI configuration (Mode 0 or Mode 3 required) */
    uint32_t      spi_timeout_ms;  /*!< SPI transfer timeout in milliseconds (0 uses default) */
    uint32_t      lock_timeout_us; /*!< Mutex lock timeout in microseconds */
    sint8_t       pin_rst;         /*!< Active-low hardware reset GPIO pin (-1 if unused) */
    sint8_t       pin_int;         /*!< Active-low interrupt GPIO pin (-1 if unused) */
} ze_w5500_conf_t;

/** @brief Optional TCP role applied automatically by ZE_W5500_SocketOpen */
typedef enum ze_w5500_tcp_mode_e {
    ZE_W5500_TCP_MODE_NONE    = 0U, /*!< Open only (SOCK_INIT) */
    ZE_W5500_TCP_MODE_LISTEN  = 1U, /*!< Server mode: issue LISTEN after OPEN (SOCK_LISTEN) */
    ZE_W5500_TCP_MODE_CONNECT = 2U, /*!< Client mode: issue CONNECT to remote_ip:remote_port */
} ze_w5500_tcp_mode_t;

/** @brief TCP-specific extended configuration passed via ze_w5500_sock_conf_t.p_extend */
typedef struct ze_w5500_tcp_ext_st {
    ze_w5500_tcp_mode_t tcp_mode;    /*!< Optional TCP server/client action after OPEN */
    uint32_t            remote_ip;   /*!< Remote peer IPv4 for TCP client CONNECT (host byte order) */
    uint16_t            remote_port; /*!< Remote peer port for TCP client CONNECT (host byte order) */
    uint16_t            mss;         /*!< Optional Sn_MSSR0 Maximum Segment Size (0 uses hardware default) */
    uint8_t             kpalvtr;     /*!< Optional Sn_KPALVTR Keep-Alive timer in 5s units (0 disables) */
} ze_w5500_tcp_ext_t;

/** @brief Unified W5500 hardware socket configuration and runtime status structure */
typedef struct ze_w5500_sock_conf_st {
    uint8_t              sock_num;   /*!< Hardware socket index (0..7) */
    ze_w5500_sock_mode_t protocol;   /*!< Socket protocol mode (TCP, UDP, MACRAW, or CLOSE) */
    uint16_t             port;       /*!< Local source port in host byte order (ignored for MACRAW) */
    uint8_t              mr_flags;   /*!< Optional Sn_MR[7:4] flags (ZE_W5500_SN_MR_FLAG_*) */
    ze_w5500_buf_size_t  rx_buf_kb;  /*!< Socket RX buffer size in KB (0, 1, 2, 4, 8, 16) */
    ze_w5500_buf_size_t  tx_buf_kb;  /*!< Socket TX buffer size in KB (0, 1, 2, 4, 8, 16) */
    uint8_t              int_mask;   /*!< Configured Sn_IMR interrupt mask (0 to leave disabled) */
    ro void *p_extend;             /*!< Optional protocol-specific extension (e.g. ze_w5500_tcp_ext_t *) */
    bool                 is_open;    /*!< True if socket is currently open */
    uint8_t              hw_status;  /*!< Live hardware Sn_SR status */
    uint16_t             rx_pending; /*!< Live unread RX bytes Sn_RX_RSR */
    uint16_t             tx_free;    /*!< Live free TX bytes Sn_TX_FSR */
} ze_w5500_sock_conf_t;

/** @brief Transmit request descriptor for ZE_W5500_SocketSend (TCP & UDP) */
typedef struct ze_w5500_transfer_st {
    ze_w5500_sock_conf_t *p_socket; /*!< Target open socket handle */
    uint32_t dst_ip;    /*!< Destination IPv4 in host byte order (UDP only) */
    uint16_t dst_port;  /*!< Destination port in host byte order (UDP only) */
    ro uint8_t *p_data;             /*!< Source payload buffer */
    uint16_t data_size; /*!< Input: requested payload length in bytes */
    uint16_t sent_size; /*!< Output: actual bytes queued into TX buffer */
} ze_w5500_transfer_t;

/** @brief Receive descriptor for ZE_W5500_SocketReceive (TCP & UDP) */
typedef struct ze_w5500_receive_st {
    ze_w5500_sock_conf_t *p_socket; /*!< Target socket (NULL to auto-detect active socket with RX data) */
    uint32_t src_ip;    /*!< Output: sender IPv4 in host byte order (UDP only) */
    uint16_t src_port;  /*!< Output: sender port in host byte order (UDP only) */
    uint8_t *p_data;                /*!< Destination buffer for received payload */
    uint16_t buf_size;  /*!< Input: capacity of p_data in bytes */
    uint16_t recv_size; /*!< Output: actual payload bytes copied (0 if none pending) */
} ze_w5500_receive_t;

/** @brief Standalone W5500 hardware status snapshot populated on demand by ZE_W5500_StatusGet */
typedef struct ze_w5500_status_st {
    bool    is_link_up;                      /*!< PHYCFGR[0]: Ethernet link status (true = UP) */
    bool    is_full_duplex;                  /*!< PHYCFGR[2]: Duplex mode (true = Full, false = Half) */
    uint8_t speed_mbps;                      /*!< PHYCFGR[1]: Link speed in Mbps (100 or 10) */
    uint8_t common_ir;                       /*!< Common Interrupt Register (IR) flags */
    uint8_t sock_ir_mask;                    /*!< Socket Interrupt Register (SIR) bitmask */
    uint8_t open_sock_mask;                  /*!< Hardware bitmask: bit n = 1 when Sn_SR != SOCK_CLOSED */
    uint8_t sock_sr [ZE_W5500_SOCKET_COUNT]; /*!< Live Sn_SR register value for each socket 0..7 */
    uint8_t rx_used_kb;                      /*!< Total RX buffer allocated across open sockets (0..16 KB) */
    uint8_t tx_used_kb;                      /*!< Total TX buffer allocated across open sockets (0..16 KB) */
    uint8_t rx_free_kb;                      /*!< Remaining unallocated RX buffer (16 - rx_used_kb KB) */
    uint8_t tx_free_kb;                      /*!< Remaining unallocated TX buffer (16 - tx_used_kb KB) */
} ze_w5500_status_t;

/** @brief Decoded W5500 interrupt snapshot identifying active sockets and event flags */
typedef struct ze_w5500_int_info_st {
    uint8_t common_ir;                       /*!< Common Interrupt Register (IR) flags */
    uint8_t sock_ir_mask;                    /*!< Socket Interrupt Register (SIR) bitmask (bit n = Socket n) */
    uint8_t sock_ir [ZE_W5500_SOCKET_COUNT]; /*!< Per-socket Sn_IR flags for each bit set in sock_ir_mask */
} ze_w5500_int_info_t;

/** @brief Forward declaration of W5500 runtime instance control block */
typedef struct ze_w5500_instance_st ze_w5500_instance_t;

/** @brief   Prototype for optional W5500 interrupt notification callback
 *  @param   p_ctrl    Pointer to W5500 instance control block
 *  @param   p_context User context pointer passed during callback registration */
typedef void (*ze_w5500_callback_t)(inout ze_w5500_instance_t rw_ptr p_ctrl, rw void rw_ptr p_context);

/** @brief Statically allocated W5500 controller instance (zero dynamic heap allocation) */
struct ze_w5500_instance_st {
    uint32_t             open;                            /*!< Magic key indicating initialized instance */
    ro ze_w5500_conf_t *p_conf;                          /*!< Pointer to active configuration structure */
    ze_spi_instance_t    spi_ctrl;                        /*!< Underlying bare-metal SPI controller instance */
    ze_atomic_bool_t     lock;                            /*!< Pure C11 atomic spinlock (RTOS-independent) */
    ze_w5500_callback_t  p_callback;                      /*!< Optional user callback for W5500 interrupt events */
    void *p_context;                                     /*!< User context passed back to p_callback */
    ze_w5500_sock_conf_t sockets [ZE_W5500_SOCKET_COUNT]; /*!< Per-socket config, state, and buffer allocation table */
    uint8_t              rx_used_kb;                      /*!< Total RX buffer currently allocated (0..16 KB) */
    uint8_t              tx_used_kb;                      /*!< Total TX buffer currently allocated (0..16 KB) */
    bool                 sockets_zeroed;                  /*!< True once reset-default 2KB socket buffers are cleared */
    ze_w5500_frame_buf_t tx_buf;                          /*!< Word-aligned DRAM transmit frame buffer for GDMA bursts */
    ze_w5500_frame_buf_t rx_buf;                          /*!< Word-aligned DRAM receive frame buffer for GDMA bursts */
};

/* EXPORTED VARIABLES ************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief Default W5500 configuration pre-populated with target board pinout from FW-Config.h */
extern ze_w5500_conf_t *gp_ze_w5500_config;

/** @brief Pre-placed static primary W5500 controller instance in internal DRAM (zero malloc) */
extern ze_w5500_instance_t g_ze_w5500_ctrl;

/* SHARED VARIABLES **************************************************************************************************************
 ********************************************************************************************************************************/

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/* Lifecycle & Hardware Control **************************************************************************************************/

/** @brief   Initialize W5500 control block, GPIO control pins (RST/INT), and underlying bare-metal SPI bus
 *  @param   p_ctrl Pointer to statically allocated W5500 instance control block
 *  @param   p_conf Pointer to read-only W5500 configuration structure
 *  @retval  ZE_SUCCESS            Controller initialized and SPI bus opened
 *  @retval  ZE_ERR_INVALID_ARG    p_ctrl or p_conf is NULL, or SPI mode is not Mode 0/3
 *  @retval  ZE_ERR_ALREADY_OPENED Instance is already open */
ze_err_t ZE_W5500_Open(inout ze_w5500_instance_t rw_ptr p_ctrl, ro ze_w5500_conf_t ro_ptr p_conf);

/** @brief   Close W5500 controller instance and release the underlying SPI bus
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @retval  ZE_SUCCESS         Controller closed cleanly
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open */
ze_err_t ZE_W5500_Close(inout ze_w5500_instance_t rw_ptr p_ctrl);

/** @brief   Perform hardware reset via the RST pin and wait for W5500 internal PLL lock
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @retval  ZE_SUCCESS           Hardware reset completed
 *  @retval  ZE_ERR_INVALID_ARG   p_ctrl is NULL or not open
 *  @retval  ZE_ERR_NOT_SUPPORTED RST pin is not configured (pin_rst < 0) */
ze_err_t ZE_W5500_HwReset(inout ze_w5500_instance_t rw_ptr p_ctrl);

/** @brief   Trigger W5500 software reset via MR[7] and wait until hardware clears the reset bit
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @retval  ZE_SUCCESS         Software reset completed
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open
 *  @retval  ZE_ERR_TIMEOUT     Hardware did not clear MR.RST within poll limit */
ze_err_t ZE_W5500_SwReset(inout ze_w5500_instance_t rw_ptr p_ctrl);

/** @brief   Read W5500 silicon chip version from VERSIONR (0x0039, expected value 0x04)
 *  @param   p_ctrl    Pointer to initialized W5500 instance control block
 *  @param   p_version Pointer to receive the 8-bit chip version code
 *  @retval  ZE_SUCCESS         Version read successfully
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl or p_version is NULL, or instance not open */
ze_err_t ZE_W5500_VersionGet(inout ze_w5500_instance_t rw_ptr p_ctrl, out uint8_t rw_ptr p_version);

/** @brief   Check whether the W5500 active-low INT pin is currently asserted
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_is_active Pointer to receive interrupt assertion state (true when INT pin is LOW)
 *  @retval  ZE_SUCCESS           Pin state read successfully
 *  @retval  ZE_ERR_INVALID_ARG   p_ctrl or p_is_active is NULL, or instance not open
 *  @retval  ZE_ERR_NOT_SUPPORTED INT pin is not configured (pin_int < 0) */
ze_err_t ZE_W5500_IsIntActive(ro ze_w5500_instance_t ro_ptr p_ctrl, out bool rw_ptr p_is_active);

/** @brief   Register an optional user callback and context for W5500 interrupt notifications
 *  @param   p_ctrl     Pointer to initialized W5500 instance control block
 *  @param   p_callback Callback function pointer (NULL to unregister)
 *  @param   p_context  User context pointer forwarded to callback
 *  @retval  ZE_SUCCESS         Callback updated
 *  @retval  ZE_ERR_INVALID_ARG p_ctrl is NULL or not open */
ze_err_t ZE_W5500_CallbackSet(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_callback_t p_callback,
                              rw void rw_ptr p_context);

/* Thread-Safe Register & Burst Access *******************************************************************************************/

/** @brief   Read an 8-bit register value using 1-byte Fixed Data Length Mode (CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   p_val    Pointer to receive the 8-bit register value
 *  @retval  ZE_SUCCESS         Register read completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegRead8(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                           out uint8_t rw_ptr p_val);

/** @brief   Write an 8-bit register value using 1-byte Fixed Data Length Mode (CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   val      8-bit value to write
 *  @retval  ZE_SUCCESS         Register write completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegWrite8(inout ze_w5500_instance_t rw_ptr p_ctrl,                                                             \
                            in    ze_w5500_bsb_t             bsb,                                                                \
                            in    uint16_t                   reg_addr,                                                           \
                            in    uint8_t                    val);

/** @brief   Read a 16-bit Big-Endian register value into host byte order (FDM2, CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   p_val    Pointer to receive the 16-bit host-order value
 *  @retval  ZE_SUCCESS         Register read completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegRead16(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                            out uint16_t rw_ptr p_val);

/** @brief   Write a 16-bit host-order value in Big-Endian format (FDM2, CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   val      16-bit host-order value to write
 *  @retval  ZE_SUCCESS         Register write completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegWrite16(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                             in uint16_t val);

/** @brief   Read a 32-bit Big-Endian register value into host byte order (FDM4, CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   p_val    Pointer to receive the 32-bit host-order value
 *  @retval  ZE_SUCCESS         Register read completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open50
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegRead32(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                            out uint32_t rw_ptr p_val);

/** @brief   Write a 32-bit host-order value in Big-Endian format (FDM4, CPU FIFO fast path)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   bsb      5-bit Block Select Bits identifying Common or Socket block
 *  @param   reg_addr 16-bit register offset address
 *  @param   val      32-bit host-order value to write
 *  @retval  ZE_SUCCESS         Register write completed
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
 *  @retval  ZE_ERR_TIMEOUT     Bus mutex or SPI transaction timed out */
ze_err_t ZE_W5500_RegWrite32(inout ze_w5500_instance_t rw_ptr p_ctrl, in ze_w5500_bsb_t bsb, in uint16_t reg_addr,
                             in uint32_t val);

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
                             out uint8_t rw_ptr p_buf, in uint16_t len_bytes);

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
                              ro uint8_t ro_ptr p_data, in uint16_t len_bytes);

/* Socket Buffer & Diagnostic Utilities ******************************************************************************************/

/** @brief   Open a W5500 hardware socket (TCP/UDP/MACRAW) with configurable RX/TX buffer sizes
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_sock_conf Pointer to socket configuration (protocol, port, buffer sizes, optional tcp_mode)
 *  @retval  ZE_SUCCESS           Socket opened and verified in target Sn_SR state
 *  @retval  ZE_ERR_INVALID_ARG   Invalid pointer, socket index >= 8, invalid protocol, or port == 0
 *  @retval  ZE_ERR_INVALID_SIZE  Invalid rx_buf_kb or tx_buf_kb (must be 0, 1, 2, 4, 8, or 16)
 *  @retval  ZE_ERR_NO_MEM        Requested buffer exceeds remaining 16 KB shared RX/TX pool
 *  @retval  ZE_ERR_INVALID_STATE Socket failed to enter expected Sn_SR state after OPEN
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketOpen(inout ze_w5500_instance_t rw_ptr p_ctrl, inout ze_w5500_sock_conf_t rw_ptr p_sock_conf);

/** @brief   Close a W5500 hardware socket, release its 16 KB buffer allocation, and clear interrupts
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_sock_conf Pointer to socket configuration struct (is_open is cleared on success)
 *  @retval  ZE_SUCCESS         Socket closed cleanly (Sn_SR == SOCK_CLOSED)
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer, instance not open, or sock_num >= 8
 *  @retval  ZE_ERR_TIMEOUT     Hardware command completion timed out */
ze_err_t ZE_W5500_SocketClose(inout ze_w5500_instance_t rw_ptr p_ctrl, inout ze_w5500_sock_conf_t rw_ptr p_sock_conf);

/** @brief   Transmit payload over an open TCP or UDP socket described by p_tx->p_socket
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @param   p_tx   Transfer descriptor (p_socket, dst_ip/dst_port for UDP, p_data, data_size, sent_size)
 *  @retval  ZE_SUCCESS           Payload queued and SEND issued
 *  @retval  ZE_ERR_INVALID_ARG   Invalid pointer, invalid socket, or zero data_size
 *  @retval  ZE_ERR_INVALID_STATE Socket is not in a valid connected/open state
 *  @retval  ZE_ERR_NO_MEM        Insufficient TX buffer space for UDP datagram
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketSend(inout ze_w5500_instance_t rw_ptr p_ctrl, inout ze_w5500_transfer_t rw_ptr p_tx);

/** @brief   Receive payload from a TCP or UDP socket (non-blocking)
 *  @note    If p_rx->p_socket is NULL, scans SIR and open sockets for pending RX data and sets p_rx->p_socket
 *  @param   p_ctrl Pointer to initialized W5500 instance control block
 *  @param   p_rx   Receive descriptor (p_socket, p_data, buf_size; outputs src_ip, src_port, recv_size)
 *  @retval  ZE_SUCCESS           Receive completed (check p_rx->recv_size)
 *  @retval  ZE_ERR_INVALID_ARG   Invalid pointer, invalid socket, or zero buf_size
 *  @retval  ZE_ERR_INVALID_STATE Target socket is not in valid UDP/TCP state
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketReceive(inout ze_w5500_instance_t rw_ptr p_ctrl, inout ze_w5500_receive_t rw_ptr p_rx);

/** @brief   Query tracked configuration and live hardware status of a single socket
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_sock_conf In/out struct (reads p_sock_conf->sock_num, fills tracked config and live Sn_SR/RSR/FSR)
 *  @retval  ZE_SUCCESS         Socket information retrieved
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer, instance not open, or sock_num >= 8 */
ze_err_t ZE_W5500_SocketInfoGet(inout ze_w5500_instance_t rw_ptr p_ctrl, inout ze_w5500_sock_conf_t rw_ptr p_sock_conf);

/** @brief   Read live W5500 hardware status snapshot (PHY link, interrupts, open sockets via Sn_SR, 16KB pool)
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   p_status Output standalone status structure
 *  @retval  ZE_SUCCESS         Status snapshot retrieved
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer or instance not open */
ze_err_t ZE_W5500_StatusGet(inout ze_w5500_instance_t rw_ptr p_ctrl, out ze_w5500_status_t rw_ptr p_status);

/** @brief   Enable hardware interrupts for a socket in Sn_IMR and SIMR
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_sock_conf In/out socket config (uses sock_num; updates p_sock_conf->int_mask = sn_imr_mask)
 *  @param   sn_imr_mask Bitmask of ZE_W5500_SN_IR_* events to enable
 *  @retval  ZE_SUCCESS         Socket interrupt enabled
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer, instance not open, or sock_num >= 8 */
ze_err_t ZE_W5500_SocketIntEnable(inout ze_w5500_instance_t rw_ptr p_ctrl, inout ze_w5500_sock_conf_t rw_ptr p_sock_conf,
                                  in uint8_t sn_imr_mask);

/** @brief   Disable hardware interrupts for a socket in SIMR and Sn_IMR
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_sock_conf In/out socket config (uses sock_num; clears p_sock_conf->int_mask)
 *  @retval  ZE_SUCCESS         Socket interrupt disabled
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer, instance not open, or sock_num >= 8 */
ze_err_t ZE_W5500_SocketIntDisable(inout ze_w5500_instance_t rw_ptr p_ctrl, inout ze_w5500_sock_conf_t rw_ptr p_sock_conf);

/** @brief   Read Common IR and Socket SIR/Sn_IR to identify which socket(s) triggered an interrupt
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_int_info  Output snapshot containing common_ir, sock_ir_mask (SIR), and per-socket Sn_IR
 *  @param   clear_flags If true, clear read interrupt flags in Sn_IR and IR
 *  @retval  ZE_SUCCESS         Interrupt status read (and cleared if requested)
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer or instance not open */
ze_err_t ZE_W5500_IntStatusGet(inout ze_w5500_instance_t rw_ptr p_ctrl, out ze_w5500_int_info_t rw_ptr p_int_info,
                               in bool clear_flags);

/** @brief   Flush all unread data in a socket RX buffer by syncing Sn_RX_RD to Sn_RX_WR and issuing RECV
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_sock_conf Pointer to socket config (uses p_sock_conf->sock_num)
 *  @retval  ZE_SUCCESS         Socket RX buffer flushed cleanly
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer, instance not open, or sock_num >= 8
 *  @retval  ZE_ERR_TIMEOUT     Hardware command completion timed out */
ze_err_t ZE_W5500_SocketRxClear(inout ze_w5500_instance_t rw_ptr p_ctrl, ro ze_w5500_sock_conf_t ro_ptr p_sock_conf);

/** @brief   Execute a 5-byte SPI loopback diagnostic frame (3B VERSIONR read header + 2B test bytes)
 *  @param   p_ctrl     Pointer to initialized W5500 instance control block
 *  @param   p_tx_data  Pointer to 2-byte test payload to transmit
 *  @param   p_rx_frame Pointer to 5-byte output buffer capturing raw MISO response
 *  @retval  ZE_SUCCESS         Diagnostic transaction completed
 *  @retval  ZE_ERR_INVALID_ARG Null pointer or instance not open
 *  @retval  ZE_ERR_TIMEOUT     SPI transaction timed out */
ze_err_t ZE_W5500_LoopbackTest(inout ze_w5500_instance_t rw_ptr p_ctrl, ro uint8_t ro_ptr p_tx_data,
                               out uint8_t rw_ptr p_rx_frame);

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_FOOTER

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __ETH_W5500_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/