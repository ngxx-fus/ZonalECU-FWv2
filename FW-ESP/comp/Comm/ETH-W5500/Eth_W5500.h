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

#include "Comm/ESP-SPI/SPI.h"
#include "Common/Atomic/All.h"
#include "Common/Base/All.h"
#include "Common/Error/All.h"
#include "W5500_Regs.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

ZE_HEADER

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_W5500_HEADER_BYTES       (3U)      /*!< W5500 SPI frame header size (2B address + 1B control) */
#define ZE_W5500_MAX_PAYLOAD_BYTES  (1500U)   /*!< Maximum single SPI payload transfer size in bytes */
#define ZE_W5500_FRAME_BUF_BYTES    (1504U)   /*!< 4-byte aligned frame buffer size (3B header + 1500B payload + 1B pad) */
#define ZE_W5500_FRAME_BUF_WORDS    (376U)    /*!< Frame buffer size expressed in 32-bit words (1504 / 4) */

#define ZE_W5500_DEFAULT_TIMEOUT_MS (100U)    /*!< Default SPI transaction timeout in milliseconds */
#define ZE_W5500_DEFAULT_LOCK_US    (100000U) /*!< Default mutex acquisition timeout in microseconds (100 ms) */
#define ZE_W5500_RESET_HOLD_US      (600U)    /*!< Hardware RST low pulse width (W5500 datasheet minimum: 500 us) */
#define ZE_W5500_PLL_LOCK_WAIT_MS   (50U)     /*!< Post-reset settle delay for internal PLL lock */

#define ZE_W5500_LOOPBACK_TX_BYTES  (2U)      /*!< Payload length for SPI loopback diagnostic */
#define ZE_W5500_LOOPBACK_RX_BYTES  (5U)      /*!< Total SPI frame length (3B header + 2B payload) for loopback diagnostic */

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

/** @brief W5500 hardware socket configuration structure */
typedef struct ze_w5500_sock_cfg_st {
    uint8_t              sock_num;  /*!< Hardware socket index (0..7) */
    ze_w5500_sock_mode_t protocol;  /*!< Socket protocol mode (TCP, UDP, or MACRAW on socket 0) */
    uint16_t             port;      /*!< Local source port in host byte order (ignored for MACRAW) */
    uint8_t              mr_flags;  /*!< Optional Sn_MR[7:4] flags (ZE_W5500_SN_MR_FLAG_*) */
    ze_w5500_buf_size_t  rx_buf_kb; /*!< Socket RX buffer size in KB (0, 1, 2, 4, 8, 16) */
    ze_w5500_buf_size_t  tx_buf_kb; /*!< Socket TX buffer size in KB (0, 1, 2, 4, 8, 16) */
} ze_w5500_sock_cfg_t;

/** @brief Tracked state and live hardware status of a single W5500 socket */
typedef struct ze_w5500_sock_info_st {
    bool                 is_open;    /*!< True if socket is currently open */
    ze_w5500_sock_mode_t protocol;   /*!< Configured protocol mode (TCP, UDP, MACRAW, or CLOSE) */
    uint16_t             port;       /*!< Bound local source port in host byte order */
    uint8_t              mr_flags;   /*!< Configured Sn_MR[7:4] option flags */
    ze_w5500_buf_size_t  rx_buf_kb;  /*!< Allocated RX buffer size in KB */
    ze_w5500_buf_size_t  tx_buf_kb;  /*!< Allocated TX buffer size in KB */
    uint8_t              int_mask;   /*!< Configured Sn_IMR interrupt mask */
    uint8_t              hw_status;  /*!< Live hardware Sn_SR status (populated by SocketInfoGet) */
    uint16_t             rx_pending; /*!< Live unread RX bytes Sn_RX_RSR (populated by SocketInfoGet) */
    uint16_t             tx_free;    /*!< Live free TX bytes Sn_TX_FSR (populated by SocketInfoGet) */
} ze_w5500_sock_info_t;

/** @brief Summary of shared 16 KB RX/TX buffer allocation and active sockets */
typedef struct ze_w5500_buf_usage_st {
    uint8_t open_sock_mask; /*!< Bitmask of currently open sockets (bit n = Socket n) */
    uint8_t rx_used_kb;     /*!< Total RX buffer allocated across open sockets (0..16 KB) */
    uint8_t tx_used_kb;     /*!< Total TX buffer allocated across open sockets (0..16 KB) */
    uint8_t rx_free_kb;     /*!< Remaining unallocated RX buffer (16 - rx_used_kb KB) */
    uint8_t tx_free_kb;     /*!< Remaining unallocated TX buffer (16 - tx_used_kb KB) */
} ze_w5500_buf_usage_t;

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
    ze_w5500_sock_info_t sockets [ZE_W5500_SOCKET_COUNT]; /*!< Per-socket state and buffer allocation table */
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
 *  @retval  ZE_ERR_INVALID_ARG Invalid argument or instance not open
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
 *  @param   p_ctrl     Pointer to initialized W5500 instance control block
 *  @param   p_sock_cfg Pointer to socket configuration (protocol, port, buffer sizes)
 *  @retval  ZE_SUCCESS           Socket opened and verified in target Sn_SR state
 *  @retval  ZE_ERR_INVALID_ARG   Invalid pointer, socket index >= 8, invalid protocol, or port == 0
 *  @retval  ZE_ERR_INVALID_SIZE  Invalid rx_buf_kb or tx_buf_kb (must be 0, 1, 2, 4, 8, or 16)
 *  @retval  ZE_ERR_INVALID_STATE Socket failed to enter expected Sn_SR state after OPEN
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketOpen(inout ze_w5500_instance_t rw_ptr p_ctrl, ro ze_w5500_sock_cfg_t ro_ptr p_sock_cfg);

/** @brief   Open a W5500 UDP socket with configurable RX/TX buffer sizes
 *  @param   p_ctrl    Pointer to initialized W5500 instance control block
 *  @param   sock_num  Target hardware socket index (0..7)
 *  @param   port      Local UDP port in host byte order (non-zero)
 *  @param   rx_buf_kb Socket RX buffer size in KB (0, 1, 2, 4, 8, 16)
 *  @param   tx_buf_kb Socket TX buffer size in KB (0, 1, 2, 4, 8, 16)
 *  @retval  ZE_SUCCESS           UDP socket opened (Sn_SR == SOCK_UDP)
 *  @retval  ZE_ERR_INVALID_ARG   Invalid instance, sock_num >= 8, or port == 0
 *  @retval  ZE_ERR_INVALID_SIZE  Invalid rx_buf_kb or tx_buf_kb
 *  @retval  ZE_ERR_INVALID_STATE Socket failed to enter SOCK_UDP state
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketUdpOpen(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num, in uint16_t port,
                                in ze_w5500_buf_size_t rx_buf_kb, in ze_w5500_buf_size_t tx_buf_kb);

/** @brief   Open a W5500 TCP socket with configurable RX/TX buffer sizes
 *  @param   p_ctrl    Pointer to initialized W5500 instance control block
 *  @param   sock_num  Target hardware socket index (0..7)
 *  @param   port      Local TCP port in host byte order (non-zero)
 *  @param   rx_buf_kb Socket RX buffer size in KB (0, 1, 2, 4, 8, 16)
 *  @param   tx_buf_kb Socket TX buffer size in KB (0, 1, 2, 4, 8, 16)
 *  @retval  ZE_SUCCESS           TCP socket initialized (Sn_SR == SOCK_INIT)
 *  @retval  ZE_ERR_INVALID_ARG   Invalid instance, sock_num >= 8, or port == 0
 *  @retval  ZE_ERR_INVALID_SIZE  Invalid rx_buf_kb or tx_buf_kb
 *  @retval  ZE_ERR_INVALID_STATE Socket failed to enter SOCK_INIT state
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketTcpOpen(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num, in uint16_t port,
                                in ze_w5500_buf_size_t rx_buf_kb, in ze_w5500_buf_size_t tx_buf_kb);

/** @brief   Transition an open TCP socket (SOCK_INIT) into passive LISTEN mode
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   sock_num Target hardware socket index (0..7)
 *  @retval  ZE_SUCCESS           TCP socket listening (Sn_SR == SOCK_LISTEN)
 *  @retval  ZE_ERR_INVALID_ARG   Invalid instance or sock_num >= 8
 *  @retval  ZE_ERR_INVALID_STATE Socket failed to enter SOCK_LISTEN state
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketTcpListen(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num);

/** @brief   Close a W5500 hardware socket and clear its pending interrupt flags
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   sock_num Target hardware socket index (0..7)
 *  @retval  ZE_SUCCESS         Socket closed cleanly (Sn_SR == SOCK_CLOSED)
 *  @retval  ZE_ERR_INVALID_ARG Invalid instance or sock_num >= 8
 *  @retval  ZE_ERR_TIMEOUT     Hardware command completion timed out */
ze_err_t ZE_W5500_SocketClose(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num);

/** @brief   Query tracked configuration and live hardware status of a socket
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   sock_num Target hardware socket index (0..7)
 *  @param   p_info   Output struct receiving tracked config and live Sn_SR/Sn_RX_RSR/Sn_TX_FSR
 *  @retval  ZE_SUCCESS         Socket information retrieved
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer, instance not open, or sock_num >= 8 */
ze_err_t ZE_W5500_SocketInfoGet(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num,
                                out ze_w5500_sock_info_t rw_ptr p_info);

/** @brief   Query shared 16 KB RX/TX buffer usage and active socket bitmask
 *  @param   p_ctrl  Pointer to initialized W5500 instance control block
 *  @param   p_usage Output struct receiving used/free KB and open socket bitmask
 *  @retval  ZE_SUCCESS         Buffer usage retrieved
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer or instance not open */
ze_err_t ZE_W5500_BufferUsageGet(ro ze_w5500_instance_t ro_ptr p_ctrl, out ze_w5500_buf_usage_t rw_ptr p_usage);

/** @brief   Enable hardware interrupts for a specific socket in Sn_IMR and SIMR
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   sock_num    Target hardware socket index (0..7)
 *  @param   sn_imr_mask Bitmask of ZE_W5500_SN_IR_* events to enable
 *  @retval  ZE_SUCCESS         Socket interrupt enabled
 *  @retval  ZE_ERR_INVALID_ARG Invalid instance or sock_num >= 8 */
ze_err_t ZE_W5500_SocketIntEnable(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num, in uint8_t sn_imr_mask);

/** @brief   Disable hardware interrupts for a specific socket in SIMR and Sn_IMR
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   sock_num Target hardware socket index (0..7)
 *  @retval  ZE_SUCCESS         Socket interrupt disabled
 *  @retval  ZE_ERR_INVALID_ARG Invalid instance or sock_num >= 8 */
ze_err_t ZE_W5500_SocketIntDisable(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num);

/** @brief   Read Common IR and Socket SIR/Sn_IR to identify which socket(s) triggered an interrupt
 *  @param   p_ctrl      Pointer to initialized W5500 instance control block
 *  @param   p_int_info  Output snapshot containing common_ir, sock_ir_mask (SIR), and per-socket Sn_IR
 *  @param   clear_flags If true, clear read interrupt flags in Sn_IR and IR
 *  @retval  ZE_SUCCESS         Interrupt status read (and cleared if requested)
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer or instance not open */
ze_err_t ZE_W5500_IntStatusGet(inout ze_w5500_instance_t rw_ptr p_ctrl, out ze_w5500_int_info_t rw_ptr p_int_info,
                               in bool clear_flags);

/** @brief   Transmit payload bytes over an established TCP socket
 *  @param   p_ctrl       Pointer to initialized W5500 instance control block
 *  @param   sock_num     Target hardware socket index (0..7)
 *  @param   p_data       Source payload buffer
 *  @param   len_bytes    Requested payload length in bytes (> 0)
 *  @param   p_sent_bytes Output receiving actual number of bytes queued into TX buffer
 *  @retval  ZE_SUCCESS           Payload queued and SEND issued
 *  @retval  ZE_ERR_INVALID_ARG   Invalid pointer, sock_num >= 8, or len_bytes == 0
 *  @retval  ZE_ERR_INVALID_STATE Socket is not in ESTABLISHED or CLOSE_WAIT state
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketTcpSend(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num, ro uint8_t ro_ptr p_data,
                                in uint16_t len_bytes, out uint16_t rw_ptr p_sent_bytes);

/** @brief   Receive available payload bytes from an established TCP socket (non-blocking)
 *  @param   p_ctrl        Pointer to initialized W5500 instance control block
 *  @param   sock_num      Target hardware socket index (0..7)
 *  @param   p_buf         Destination buffer for received payload
 *  @param   max_len_bytes Maximum number of bytes to read (> 0)
 *  @param   p_recv_bytes  Output receiving actual bytes read (0 if no data pending)
 *  @retval  ZE_SUCCESS         Read completed (check *p_recv_bytes)
 *  @retval  ZE_ERR_INVALID_ARG Invalid pointer, sock_num >= 8, or max_len_bytes == 0
 *  @retval  ZE_ERR_TIMEOUT     Hardware command completion timed out */
ze_err_t ZE_W5500_SocketTcpRecv(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num, out uint8_t rw_ptr p_buf,
                                in uint16_t max_len_bytes, out uint16_t rw_ptr p_recv_bytes);

/** @brief   Transmit a UDP datagram to a destination IPv4 address and port
 *  @param   p_ctrl    Pointer to initialized W5500 instance control block
 *  @param   sock_num  Target hardware socket index (0..7)
 *  @param   dst_ip    Destination IPv4 address in host byte order (e.g. 0x0A000001U)
 *  @param   dst_port  Destination UDP port in host byte order (non-zero)
 *  @param   p_data    Source payload buffer
 *  @param   len_bytes Datagram payload length in bytes (> 0)
 *  @retval  ZE_SUCCESS           Datagram queued and SEND issued
 *  @retval  ZE_ERR_INVALID_ARG   Invalid pointer, sock_num >= 8, dst_ip == 0, dst_port == 0, or len_bytes == 0
 *  @retval  ZE_ERR_INVALID_STATE Socket is not in SOCK_UDP state
 *  @retval  ZE_ERR_NO_MEM        Insufficient free space in socket TX buffer
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketUdpSendTo(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num, in uint32_t dst_ip,
                                  in uint16_t dst_port, ro uint8_t ro_ptr p_data, in uint16_t len_bytes);

/** @brief   Receive one UDP datagram (including peer IPv4/port) from a UDP socket (non-blocking)
 *  @param   p_ctrl        Pointer to initialized W5500 instance control block
 *  @param   sock_num      Target hardware socket index (0..7)
 *  @param   p_src_ip      Optional output receiving sender IPv4 address in host byte order (may be NULL)
 *  @param   p_src_port    Optional output receiving sender UDP port in host byte order (may be NULL)
 *  @param   p_buf         Destination buffer for datagram payload
 *  @param   max_len_bytes Capacity of p_buf in bytes
 *  @param   p_recv_bytes  Output receiving payload bytes copied (0 if no packet pending)
 *  @retval  ZE_SUCCESS           Packet processed (check *p_recv_bytes)
 *  @retval  ZE_ERR_INVALID_ARG   Invalid p_ctrl, p_buf, p_recv_bytes, or sock_num >= 8
 *  @retval  ZE_ERR_INVALID_STATE Socket is not in SOCK_UDP state
 *  @retval  ZE_ERR_TIMEOUT       Hardware command completion timed out */
ze_err_t ZE_W5500_SocketUdpRecvFrom(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num, out uint32_t rw_ptr p_src_ip,
                                    out uint16_t rw_ptr p_src_port, out uint8_t rw_ptr p_buf, in uint16_t max_len_bytes,
                                    out uint16_t rw_ptr p_recv_bytes);

/** @brief   Flush all unread data in a socket RX buffer by syncing Sn_RX_RD to Sn_RX_WR and issuing RECV
 *  @param   p_ctrl   Pointer to initialized W5500 instance control block
 *  @param   sock_num Target hardware socket index (0..7)
 *  @retval  ZE_SUCCESS         Socket RX buffer flushed cleanly
 *  @retval  ZE_ERR_INVALID_ARG Invalid instance or sock_num >= 8
 *  @retval  ZE_ERR_TIMEOUT     Hardware command completion timed out */
ze_err_t ZE_W5500_SocketRxClear(inout ze_w5500_instance_t rw_ptr p_ctrl, in uint8_t sock_num);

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