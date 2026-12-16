

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __SOMEIP_SD_H__
#define __SOMEIP_SD_H__

/** @brief   SOME/IP Service Discovery: server side public API (chapter 5.1)
 *  @details The ZECU only offers services (SD server): it sends Offer / StopOffer, answers Find, and accepts
 *           Subscribe / StopSubscribe for its eventgroups. Only IPv4 and UDP are supported, and events are always
 *           sent to the endpoint given by the client (MULTICAST_THRESHOLD = 0, [PRS_SOMEIPSD_00851]).
 *           The transport is behind someip_server_send_t, the time comes from the caller (now_ms), and the
 *           random delays come from someip_sd_rand_t, so this module has no dependency on the driver.
 *  @see     AUTOSAR_PRS_SOMEIPServiceDiscoveryProtocol (FO R22-11) */

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include "Macros.h"
#include "SOMEIP_Event.h"
#include "SOMEIP_Server.h"
#include "SOMEIP_Types.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

HEADER_CPP

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief  Flags byte of the SD header (Figure 5.3)                       [PRS_SOMEIPSD_00254] [00259] [00702] */
#define SOMEIP_SD_FLAG_REBOOT        (0x80U)
#define SOMEIP_SD_FLAG_UNICAST       (0x40U) /*!< Always sent as 1 [PRS_SOMEIPSD_00540] */

/** @brief  Byte 3 of an entry: number of options of run 1 (high nibble) and run 2 (low nibble) [PRS_SOMEIPSD_00268] */
#define SOMEIP_SD_NUM_OPT1_SHIFT     (4U)
#define SOMEIP_SD_NUM_OPT_MASK       (0x0FU)

/** @brief  Counter of an eventgroup entry: low nibble of byte 13 [PRS_SOMEIPSD_00270] */
#define SOMEIP_SD_COUNTER_MASK       (0x0FU)

/** @brief  TTL is 24 bit                                                           [PRS_SOMEIPSD_00268] [00356] */
#define SOMEIP_SD_TTL_MASK           (0x00FFFFFFUL)
#define SOMEIP_SD_TTL_STOP           (0x00000000UL) /*!< StopOffer, StopSubscribe, Nack [PRS_SOMEIPSD_00842] */
#define SOMEIP_SD_TTL_INFINITE       (0x00FFFFFFUL) /*!< Valid until the next reboot */
#define SOMEIP_SD_MS_PER_S           (1000UL)       /*!< TTL is in seconds, timers are in ms */

/** @brief  Largest Subscribe TTL kept as a timer: TTL * 1000 ms stays below 2^31, the limit of the wrap-safe time
 *          compare. A longer TTL is kept as infinite (design choice, about 24.8 days) */
#define SOMEIP_SD_TTL_MAX_TIMED_S    (0x7FFFFFFFUL / SOMEIP_SD_MS_PER_S)

/** @brief  Largest REPETITIONS_MAX: the last timer is (1U << (REPETITIONS_MAX - 1)) * REPETITIONS_BASE_DELAY, and a shift
 *          by 32 or more is undefined for uint32_t [PRS_SOMEIPSD_00405] [00406] */
#define SOMEIP_SD_REPETITIONS_MAX_LIMIT (31U)

/** @brief  "Any" values of a Find entry [PRS_SOMEIPSD_00351] */
#define SOMEIP_SD_MINOR_VERSION_ANY  (0xFFFFFFFFUL)

/** @brief  Byte 3 of every option: discardable flag in bit 7, bits 6..0 reserved [PRS_SOMEIPSD_00273] */
#define SOMEIP_SD_OPT_DISCARDABLE    (0x80U)

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief  Fixed SOME/IP header values of every SD message                       [PRS_SOMEIPSD_00151] .. [00164] */
enum e_someip_sd_header_value {
    SOMEIP_SD_SERVICE_ID        = 0xFFFF,
    SOMEIP_SD_METHOD_ID         = 0x8100,
    SOMEIP_SD_CLIENT_ID         = 0x0000,
    SOMEIP_SD_INTERFACE_VERSION = 0x01,
    SOMEIP_SD_PORT              = 30490, /*!< Default SD_PORT (Table 6.1), source and destination [00600] [00601] */
};

/** @brief   Sizes of the SD part of a message (after the 16 byte SOME/IP header)
 *  @note    | Flags 1 | Reserved 3 | Length of Entries 4 | Entries | Length of Options 4 | Options |
 *           [PRS_SOMEIPSD_00251] [00265] */
enum e_someip_sd_size {
    SOMEIP_SD_FLAGS_RESERVED_SIZE = 4,
    SOMEIP_SD_ARRAY_LENGTH_SIZE   = 4,
    SOMEIP_SD_PAYLOAD_MIN         = 12, /*!< Empty SD message, shorter is discarded [PRS_SOMEIPSD_00125] */
    SOMEIP_SD_ENTRY_SIZE          = 16, /*!< Service and eventgroup entry [PRS_SOMEIPSD_00268] [00270] */
    SOMEIP_SD_OPT_HEADER_SIZE     = 3,  /*!< Length 2 + Type 1, NOT counted by the option Length */
    SOMEIP_SD_OPT_IPV4_LENGTH     = 9,  /*!< Length field of IPv4 Endpoint / Multicast / SD Endpoint */
    SOMEIP_SD_OPT_IPV4_SIZE       = 12, /*!< = SOMEIP_SD_OPT_HEADER_SIZE + SOMEIP_SD_OPT_IPV4_LENGTH */
    SOMEIP_SD_OPT_LB_LENGTH       = 5,  /*!< Load Balancing [PRS_SOMEIPSD_00544] */
    /*! One Offer / StopOffer message: SOME/IP header + SD fields + 1 entry + 1 IPv4 Endpoint option (56 bytes) */
    SOMEIP_SD_OFFER_MSG_SIZE = SOMEIP_HEADER_SIZE + SOMEIP_SD_PAYLOAD_MIN + SOMEIP_SD_ENTRY_SIZE + SOMEIP_SD_OPT_IPV4_SIZE,
};

/** @brief  Byte offsets inside the SD part, from the first payload byte */
enum e_someip_sd_payload_offset {
    SOMEIP_SD_OFS_FLAGS          = 0,
    SOMEIP_SD_OFS_RESERVED       = 1,
    SOMEIP_SD_OFS_ENTRIES_LENGTH = 4,
    SOMEIP_SD_OFS_ENTRIES        = 8,
};

/** @brief  Byte offsets inside one 16 byte entry (Figure 5.4, Figure 5.5) */
enum e_someip_sd_entry_offset {
    SOMEIP_SD_ENTRY_OFS_TYPE          = 0,
    SOMEIP_SD_ENTRY_OFS_INDEX1        = 1,
    SOMEIP_SD_ENTRY_OFS_INDEX2        = 2,
    SOMEIP_SD_ENTRY_OFS_NUM_OPTS      = 3,
    SOMEIP_SD_ENTRY_OFS_SERVICE_ID    = 4,
    SOMEIP_SD_ENTRY_OFS_INSTANCE_ID   = 6,
    SOMEIP_SD_ENTRY_OFS_MAJOR_VERSION = 8,
    SOMEIP_SD_ENTRY_OFS_TTL           = 9,  /*!< 3 bytes */
    SOMEIP_SD_ENTRY_OFS_MINOR_VERSION = 12, /*!< Service entry only, 4 bytes */
    SOMEIP_SD_ENTRY_OFS_COUNTER       = 13, /*!< Eventgroup entry only, low nibble; byte 12 + high nibble reserved */
    SOMEIP_SD_ENTRY_OFS_EVENTGROUP_ID = 14, /*!< Eventgroup entry only */
};

/** @brief   Entry Type values (Table 5.2)
 *  @note    Stop and Nack have no own type: they are the same type with TTL = 0 [PRS_SOMEIPSD_00842].
 *           Stored as uint8_t, never as this enum. */
enum e_someip_sd_entry_type {
    SOMEIP_SD_ENTRY_FIND_SERVICE  = 0x00,
    SOMEIP_SD_ENTRY_OFFER_SERVICE = 0x01, /*!< TTL = 0: StopOfferService */
    SOMEIP_SD_ENTRY_SUBSCRIBE     = 0x06, /*!< TTL = 0: StopSubscribeEventgroup */
    SOMEIP_SD_ENTRY_SUBSCRIBE_ACK = 0x07, /*!< TTL = 0: SubscribeEventgroupNack */
};

/** @brief  Option Type values (chapter 5.1.2.4). Stored as uint8_t, never as this enum. */
enum e_someip_sd_option_type {
    SOMEIP_SD_OPT_CONFIGURATION    = 0x01,
    SOMEIP_SD_OPT_LOAD_BALANCING   = 0x02,
    SOMEIP_SD_OPT_IPV4_ENDPOINT    = 0x04,
    SOMEIP_SD_OPT_IPV6_ENDPOINT    = 0x06,
    SOMEIP_SD_OPT_IPV4_MULTICAST   = 0x14,
    SOMEIP_SD_OPT_IPV6_MULTICAST   = 0x16,
    SOMEIP_SD_OPT_IPV4_SD_ENDPOINT = 0x24, /*!< Only as first option, never referenced [00547] [00548] [00651] */
    SOMEIP_SD_OPT_IPV6_SD_ENDPOINT = 0x26,
};

/** @brief  Byte offsets inside an IPv4 Endpoint / Multicast / SD Endpoint option (Figure 5.9) [PRS_SOMEIPSD_00307] */
enum e_someip_sd_ipv4_option_offset {
    SOMEIP_SD_OPT_OFS_LENGTH      = 0,
    SOMEIP_SD_OPT_OFS_TYPE        = 2,
    SOMEIP_SD_OPT_OFS_DISCARDABLE = 3,
    SOMEIP_SD_OPT_OFS_IPV4_ADDR   = 4,
    SOMEIP_SD_OPT_OFS_RESERVED    = 8,
    SOMEIP_SD_OPT_OFS_L4_PROTO    = 9,
    SOMEIP_SD_OPT_OFS_PORT        = 10,
};

/** @brief  L4-Proto field of endpoint options (IANA) [PRS_SOMEIPSD_00307] */
enum e_someip_sd_l4_proto {
    SOMEIP_SD_L4_PROTO_TCP = 0x06,
    SOMEIP_SD_L4_PROTO_UDP = 0x11,
};

/** @brief  Reserved and special identifiers (chapter 5.1.7) */
enum e_someip_sd_special_id {
    SOMEIP_SD_SERVICE_ID_ANY       = 0xFFFF, /*!< Find only: any service [PRS_SOMEIPSD_00825] */
    SOMEIP_SD_INSTANCE_ID_ALL      = 0xFFFF, /*!< Find only, never in an eventgroup entry [PRS_SOMEIPSD_00270] */
    SOMEIP_SD_MAJOR_VERSION_ANY    = 0xFF,   /*!< Find only [PRS_SOMEIPSD_00351] */
    SOMEIP_SD_EVENTGROUP_ID_ALL    = 0xFFFF,
    SOMEIP_SD_ID_RESERVED          = 0x0000, /*!< Service ID, Instance ID and Eventgroup ID 0 are reserved */
    SOMEIP_SD_SERVICE_ID_NON_SOMEIP = 0xFFFE, /*!< Non-SOME/IP service instances [PRS_SOMEIPSD_00515] */
    SOMEIP_SD_SERVICE_ID_SD        = 0xFFFF, /*!< SOME/IP and SOME/IP-SD itself (Magic Cookie, SD) [PRS_SOMEIPSD_00515] */
};

/** @brief  Phase of one offered service instance (chapter 5.1.4.1, Figure 5.16) */
typedef enum e_someip_sd_phase {
    SOMEIP_SD_PHASE_DOWN         = 0, /*!< Not Ready: link down or service down [PRS_SOMEIPSD_00751] */
    SOMEIP_SD_PHASE_INITIAL_WAIT = 1,
    SOMEIP_SD_PHASE_REPETITION   = 2,
    SOMEIP_SD_PHASE_MAIN         = 3,
} someip_sd_phase_t;

/** @brief   Function that returns a random number, used for INITIAL_DELAY and REQUEST_RESPONSE_DELAY
 *  @param   p_ctx someip_sd_cfg_t.p_ctx
 *  @return  Any 32 bit random value */
typedef uint32_t (*someip_sd_rand_t)(INOUT void *p_ctx);

/** @brief   Decoded entry, fields in HOST byte order
 *  @note    One struct for both entry kinds: minor_version is used by service entries, counter and
 *           eventgroup_id by eventgroup entries. */
typedef struct st_someip_sd_entry {
    uint32_t               ttl_s;         /*!< 24 bit, 0 = Stop / Nack */
    uint32_t               minor_version; /*!< Service entry only */
    someip_service_id_t    service_id;
    uint16_t               instance_id;
    someip_eventgroup_id_t eventgroup_id; /*!< Eventgroup entry only */
    uint8_t                type;          /*!< Values: enum e_someip_sd_entry_type */
    uint8_t                index1;        /*!< First option of run 1 */
    uint8_t                index2;        /*!< First option of run 2 */
    uint8_t                num_opt1;      /*!< 0 = run 1 is empty */
    uint8_t                num_opt2;      /*!< 0 = run 2 is empty */
    uint8_t                major_version;
    uint8_t                counter;       /*!< Eventgroup entry only, 4 bit */
} someip_sd_entry_t;

/** @brief   Decoded option
 *  @note    endpoint is only valid for the IPv4 Endpoint, Multicast and SD Endpoint types. For other types
 *           p_raw points to the option inside the receive buffer, so it can be skipped or read later. */
typedef struct st_someip_sd_option {
    uint8_t const     *p_raw;          /*!< First byte (Length field) inside the receive buffer */
    someip_endpoint_t  endpoint;       /*!< IPv4 options only */
    uint16_t           length;         /*!< Length field: NOT counting Length and Type */
    uint8_t            type;           /*!< Values: enum e_someip_sd_option_type */
    uint8_t            is_discardable; /*!< 1 = may be ignored if the type is unknown [PRS_SOMEIPSD_00275] */
} someip_sd_option_t;

/** @brief   Zero-copy view of the SD part of a received message
 *  @warning Valid only while the receive buffer is alive. */
typedef struct st_someip_sd_message {
    uint8_t const *p_entries;   /*!< First entry */
    uint8_t const *p_options;   /*!< First option */
    uint32_t       entries_len; /*!< In bytes, multiple of SOMEIP_SD_ENTRY_SIZE */
    uint32_t       options_len; /*!< In bytes */
    uint8_t        flags;       /*!< SOMEIP_SD_FLAG_REBOOT, SOMEIP_SD_FLAG_UNICAST */
} someip_sd_message_t;

/** @brief   Session ID and Reboot flag of one sending relation           [PRS_SOMEIPSD_00255] [00256] [00631]
 *  @note    One for multicast, and one per peer for unicast. */
typedef struct st_someip_sd_tx_session {
    someip_session_id_t session_id; /*!< Next value to send, never 0 [PRS_SOMEIPSD_00159] */
    uint8_t             reboot;     /*!< 1 until session_id wraps around for the first time */
} someip_sd_tx_session_t;

/** @brief  Last Session ID and Reboot flag received on one relation, the "old" of [PRS_SOMEIPSD_00258] */
typedef struct st_someip_sd_rx_session {
    someip_session_id_t session_id;
    uint8_t             reboot;
    uint8_t             is_valid;   /*!< 0 = nothing received yet on this relation */
} someip_sd_rx_session_t;

/** @brief   State of one peer (another SD instance, e.g. the CCU)
 *  @note    The peer is identified by its SD endpoint: IPv4 SD Endpoint option if present, else source address
 *           and port [PRS_SOMEIPSD_00549]. */
typedef struct st_someip_sd_peer {
    someip_endpoint_t      sd_endpoint;
    someip_sd_tx_session_t tx_unicast;   /*!< ZECU -> peer, unicast */
    someip_sd_rx_session_t rx_multicast; /*!< Peer -> ZECU, multicast */
    someip_sd_rx_session_t rx_unicast;   /*!< Peer -> ZECU, unicast */
    uint8_t                used;         /*!< 1 = entry holds a peer, 0 = free */
} someip_sd_peer_t;

/** @brief  Eventgroup of an offered service: the events a subscriber receives */
typedef struct st_someip_sd_eventgroup_cfg {
    someip_event_id_t const *p_event_ids;   /*!< event_len entries, each configured in the publisher */
    uint16_t                 event_len;
    someip_eventgroup_id_t   eventgroup_id; /*!< Not 0x0000 and not 0xFFFF (chapter 5.1.7) */
} someip_sd_eventgroup_cfg_t;

/** @brief  One offered service instance (server service) */
typedef struct st_someip_sd_service_cfg {
    someip_sd_eventgroup_cfg_t const *p_eventgroups;  /*!< eventgroup_len entries */
    someip_endpoint_t                 endpoint;       /*!< UDP endpoint of the service, also the event source [00380] */
    uint32_t                          minor_version;
    uint32_t                          offer_ttl_s;    /*!< TTL of Offer entries, not 0 [PRS_SOMEIPSD_00356] */
    someip_service_id_t               service_id;
    uint16_t                          instance_id;    /*!< Not 0x0000 and not 0xFFFF */
    uint16_t                          eventgroup_len;
    uint8_t                           major_version;  /*!< = interface version of the service [PRS_SOMEIPSD_00845] */
} someip_sd_service_cfg_t;

/** @brief  Run time state of one offered service instance, one entry per someip_sd_service_cfg_t */
typedef struct st_someip_sd_service_state {
    uint32_t          timer_ms;          /*!< now_ms at which the next action of the phase is due */
    uint32_t          answer_due_ms;     /*!< now_ms at which the delayed answer to a multicast Find is sent */
    someip_sd_phase_t phase;
    uint8_t           run;               /*!< Repetitions already sent, Figure 5.16 */
    uint8_t           is_up;             /*!< 1 = application says the service is available [PRS_SOMEIPSD_00133] */
    uint8_t           is_answer_pending; /*!< 1 = multicast Offer owed to a multicast Find [PRS_SOMEIPSD_00417] */
} someip_sd_service_state_t;

/** @brief  One accepted subscription: one client endpoint receives one eventgroup */
typedef struct st_someip_sd_subscription {
    someip_endpoint_t client_endpoint; /*!< From the IPv4 Endpoint option of the Subscribe [PRS_SOMEIPSD_00484] */
    uint32_t          expire_ms;       /*!< now_ms + TTL; ignored when is_infinite = 1 */
    uint16_t          service_idx;     /*!< Index in someip_sd_cfg_t.p_services */
    uint16_t          eventgroup_idx;  /*!< Index in p_services[service_idx].p_eventgroups */
    uint8_t           counter;         /*!< Counter field of the Subscribe [PRS_SOMEIPSD_00270] */
    uint8_t           is_infinite;     /*!< 1 = TTL 0xFFFFFF */
    uint8_t           used;            /*!< 1 = entry holds a subscription, 0 = free */
} someip_sd_subscription_t;

/** @brief   Timing configuration (Table 6.1), all times in ms
 *  @note    Must match the configuration of the client (vsomeip JSON on the CCU). */
typedef struct st_someip_sd_timing_cfg {
    uint32_t initial_delay_min_ms;
    uint32_t initial_delay_max_ms;
    uint32_t repetitions_base_delay_ms;
    uint32_t cyclic_offer_delay_ms;         /*!< 0 = no cyclic offer in the Main Phase [PRS_SOMEIPSD_00412] */
    uint32_t request_response_delay_min_ms; /*!< Only for entries received by multicast [PRS_SOMEIPSD_00417] */
    uint32_t request_response_delay_max_ms;
    uint8_t  repetitions_max;               /*!< 0 = skip the Repetition Phase [PRS_SOMEIPSD_00409] */
} someip_sd_timing_cfg_t;

/** @brief   Configuration of the SD server
 *  @note    All tables and p_tx_buf must stay valid while SD is used. */
typedef struct st_someip_sd_cfg {
    someip_sd_service_cfg_t const *p_services;  /*!< service_len entries */
    someip_sd_service_state_t *p_states;        /*!< service_len entries */
    someip_sd_subscription_t *p_subs;           /*!< sub_len entries */
    someip_sd_peer_t *p_peers;                  /*!< peer_len entries */
    someip_publisher_t *p_pub;                  /*!< Publisher that sends the events of the eventgroups */
    uint8_t *p_tx_buf;                          /*!< Holds one SD message */
    someip_server_send_t send;                  /*!< Transport function, same type as the SOME/IP server */
    someip_sd_rand_t rand;                      /*!< Random source for the delays */
    void *p_ctx;                                /*!< Passed to send() and rand() */
    someip_endpoint_t      local_sd_endpoint;   /*!< ZECU unicast IP, UDP, SD_PORT */
    someip_endpoint_t      multicast_endpoint;  /*!< SD_MULTICAST_IP, UDP, SD_PORT [PRS_SOMEIPSD_00603] */
    someip_sd_timing_cfg_t timing;
    uint32_t               tx_buf_size;         /*!< At least SOMEIP_SD_OFFER_MSG_SIZE */
    uint16_t               service_len;
    uint16_t               sub_len;
    uint16_t               peer_len;
} someip_sd_cfg_t;

/** @brief  SD server instance */
typedef struct st_someip_sd {
    someip_sd_cfg_t        cfg;
    someip_sd_tx_session_t tx_multicast; /*!< One counter for all multicast messages [PRS_SOMEIPSD_00503] */
    uint8_t                is_link_up;
} someip_sd_t;

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/* Building blocks: pure functions, easy to test on the host */

/** @brief   Decode the SD part of a received SD message and check the array lengths
 *  @param   p_payload   First byte after the SOME/IP header
 *  @param   payload_len Number of bytes from p_payload to the end of the message
 *  @param   p_msg       Zero-copy view, valid while the receive buffer is alive
 *  @retval  SOMEIP_RES_OK          *p_msg is valid
 *  @retval  SOMEIP_RES_E_PARAM     A pointer is NULL
 *  @retval  SOMEIP_RES_E_MALFORMED Message must be discarded [PRS_SOMEIPSD_00125] [00803] */
someip_result_t SOMEIP_SD_DecodeMessage(IN uint8_t *p_payload, IN uint32_t payload_len, OUT someip_sd_message_t *p_msg);

/** @brief   Decode one 16 byte entry (Figure 5.4, Figure 5.5)
 *  @param   p_raw   First byte of the entry, SOMEIP_SD_ENTRY_SIZE bytes readable
 *  @param   p_entry Decoded entry
 *  @retval  SOMEIP_RES_OK      *p_entry is valid
 *  @retval  SOMEIP_RES_E_PARAM A pointer is NULL */
someip_result_t SOMEIP_SD_DecodeEntry(IN uint8_t *p_raw, OUT someip_sd_entry_t *p_entry);

/** @brief   Encode one 16 byte entry
 *  @param   p_entry Entry to write; for eventgroup types counter and eventgroup_id are used, else minor_version
 *  @param   p_raw   Output, SOMEIP_SD_ENTRY_SIZE bytes writable
 *  @retval  SOMEIP_RES_OK      Entry written
 *  @retval  SOMEIP_RES_E_PARAM A pointer is NULL */
someip_result_t SOMEIP_SD_EncodeEntry(IN someip_sd_entry_t *p_entry, OUT uint8_t *p_raw);

/** @brief   Decode the option at a given index of the Options Array
 *  @param   p_msg      Message view from SOMEIP_SD_DecodeMessage()
 *  @param   option_idx 0 = first option of the message [PRS_SOMEIPSD_00833]
 *  @param   p_option   Decoded option
 *  @retval  SOMEIP_RES_OK          *p_option is valid
 *  @retval  SOMEIP_RES_E_PARAM     A pointer is NULL
 *  @retval  SOMEIP_RES_E_NOT_FOUND option_idx is past the last option
 *  @retval  SOMEIP_RES_E_MALFORMED Option Length does not fit, or does not match the Type [PRS_SOMEIPSD_00130] */
someip_result_t SOMEIP_SD_DecodeOption(IN someip_sd_message_t *p_msg, IN uint8_t option_idx, OUT someip_sd_option_t *p_option);

/** @brief   Encode one IPv4 Endpoint, Multicast or SD Endpoint option (12 bytes)  [PRS_SOMEIPSD_00307] [00326] [00552]
 *  @param   type       SOMEIP_SD_OPT_IPV4_ENDPOINT, SOMEIP_SD_OPT_IPV4_MULTICAST or SOMEIP_SD_OPT_IPV4_SD_ENDPOINT
 *  @param   p_endpoint Address, port and transport to write
 *  @param   p_raw      Output, SOMEIP_SD_OPT_IPV4_SIZE bytes writable
 *  @retval  SOMEIP_RES_OK      Option written
 *  @retval  SOMEIP_RES_E_PARAM A pointer is NULL, type is not an IPv4 option, transport is unknown, or
 *                              TCP with Multicast / SD Endpoint [PRS_SOMEIPSD_00326] [00552]; p_raw is untouched */
someip_result_t SOMEIP_SD_EncodeIpv4Option(IN uint8_t type, IN someip_endpoint_t *p_endpoint, OUT uint8_t *p_raw);

/** @brief   Take the Session ID and Reboot flag for the next message of one relation, then advance it
 *  @details [PRS_SOMEIPSD_00157] [00158] [00159] [00255]
 *  @param   p_session Sending relation (multicast, or unicast to one peer)
 *  @param   p_flags   Flags byte to send, SOMEIP_SD_FLAG_UNICAST always set
 *  @note    A relation still at Session ID 0 (cleared, never used) starts as after power-on: 1 with Reboot 1.
 *  @retval  Session ID to write into the SOME/IP header, never 0 for valid parameters
 *  @retval  SOMEIP_SESSION_ID_INACTIVE (0) A pointer is NULL */
someip_session_id_t SOMEIP_SD_TxSessionNext(INOUT someip_sd_tx_session_t *p_session, OUT uint8_t *p_flags);

/** @brief   Check one received message for a reboot of its sender, then store it as the new "old" value
 *  @details [PRS_SOMEIPSD_00258]. The caller picks rx_multicast or rx_unicast of the peer by the socket the
 *           message came in on [PRS_SOMEIPSD_00631].
 *  @param   p_old      Last values received on this relation, updated by this call
 *  @param   flags      Flags byte of the received message
 *  @param   session_id Session ID of the received message
 *  @retval  true  Sender rebooted
 *  @retval  false No reboot, or first message on this relation */
bool SOMEIP_SD_IsRebootDetected(INOUT someip_sd_rx_session_t *p_old, IN uint8_t flags, IN someip_session_id_t session_id);

/* SD server */

/** @brief   Initialize the SD server: clear every table and reset the multicast session
 *  @param   p_sd  SD instance to initialize
 *  @param   p_cfg Configuration, copied into *p_sd
 *  @retval  SOMEIP_RES_OK      SD ready, every service in SOMEIP_SD_PHASE_DOWN
 *  @retval  SOMEIP_RES_E_PARAM A pointer, send or rand is NULL, a table is NULL with a length > 0,
 *                              tx_buf_size < SOMEIP_SD_OFFER_MSG_SIZE, a timing range is reversed, the last repetition
 *                              delay does not fit in uint32_t, or a service has a
 *                              reserved ID, an "any" version, a TTL out of range, a TTL not longer than
 *                              CYCLIC_OFFER_DELAY or than the longest repetition gap, a non UDP endpoint or an
 *                              invalid eventgroup.
 *                              *p_sd is untouched */
someip_result_t SOMEIP_SD_Init(OUT someip_sd_t *p_sd, IN someip_sd_cfg_t *p_cfg);

/** @brief   Report the state of the Ethernet link                                    [PRS_SOMEIPSD_00133] [00751]
 *  @param   p_sd       SD instance
 *  @param   is_link_up true = link up and IP configured
 *  @param   now_ms     Current time
 *  @details Link up: every service with is_up = 1 enters Initial Wait with its own random INITIAL_DELAY.
 *           Link down: every service enters Down without StopOffer, every subscription is removed (also from
 *           the publisher); is_up and the session counters are kept. The same state reported twice changes nothing.
 *  @retval  SOMEIP_RES_OK      State handled
 *  @retval  SOMEIP_RES_E_PARAM p_sd is NULL */
someip_result_t SOMEIP_SD_SetLinkState(INOUT someip_sd_t *p_sd, IN bool is_link_up, IN uint32_t now_ms);

/** @brief   Report that the application starts or stops offering one service      [PRS_SOMEIPSD_00133] [00427] [00428]
 *  @param   p_sd        SD instance
 *  @param   service_idx Index in someip_sd_cfg_t.p_services
 *  @details Down: the service enters the Down Phase and its subscriptions are removed (also from the publisher);
 *           a StopOffer is sent by multicast only from the Repetition or Main Phase. The same state reported
 *           twice changes nothing.
 *  @param   is_up       true = available (enter Initial Wait if the link is up), false = stop offering
 *  @param   now_ms      Current time
 *  @retval  SOMEIP_RES_OK          State handled
 *  @retval  SOMEIP_RES_E_PARAM     p_sd is NULL
 *  @retval  SOMEIP_RES_E_NOT_FOUND service_idx is not configured
 *  @retval  Other                  StopOffer could not be sent; the service is Down anyway */
someip_result_t SOMEIP_SD_SetServiceState(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN bool is_up,
                                          IN uint32_t now_ms);

/** @brief   Handle one received SD message (Find, Subscribe, StopSubscribe), answer it
 *  @param   p_sd         SD instance
 *  @param   p_rx         Decoded SOME/IP message, Message ID 0xFFFF8100
 *  @param   p_src        Source address and port of the datagram
 *  @param   is_multicast true = came in on the multicast socket, false = unicast socket
 *  @param   now_ms       Current time
 *  @details Entries are handled in order [PRS_SOMEIPSD_00263]; only Find and Subscribe / StopSubscribe, others ignored.
 *           Find: answered from the Repetition or Main Phase only [00839]; by unicast at once when received by
 *           unicast [00419] [00422], by a multicast Offer after REQUEST_RESPONSE_DELAY when received by multicast
 *           [00417] (sent by SOMEIP_SD_MainFunction()). Subscribe: Ack with the same TTL and counter [00391], or
 *           Nack [00394] [00234]; a renewal sends no initial events [00121]. StopSubscribe: no answer.
 *           Unknown IDs are ignored [00126] .. [00129]. A message without Unicast flag gets no answer [00843].
 *           A reboot of the sender removes its subscriptions first [00258].
 *  @retval  SOMEIP_RES_OK          Message handled, or ignored as the spec requires
 *  @retval  SOMEIP_RES_E_PARAM     A pointer is NULL
 *  @retval  SOMEIP_RES_E_MALFORMED Message discarded [PRS_SOMEIPSD_00125] [00803]
 *  @retval  SOMEIP_RES_E_NO_SPACE  Peer table full: message ignored
 *  @retval  Other                  An answer could not be sent; the other entries are still handled */
someip_result_t SOMEIP_SD_ProcessMessage(INOUT someip_sd_t *p_sd, IN someip_message_t *p_rx, IN someip_endpoint_t *p_src,
                                         IN bool is_multicast, IN uint32_t now_ms);

/** @brief   Periodic task: phase timers, delayed answers, expiry of subscriptions
 *  @param   p_sd   SD instance
 *  @param   now_ms Current time, may wrap around
 *  @details Removes subscriptions whose TTL ran out, sends the delayed multicast answers to multicast Find [00417]
 *           (in the Main Phase this restarts the cyclic timer, Figure 5.16), then runs the expired phase timers:
 *           Initial Wait sends the first Offer; Repetition sends REPETITIONS_MAX Offers, the delay doubling
 *           after each, and enters the Main Phase with the last one [PRS_SOMEIPSD_00416]; Main sends an Offer every
 *           CYCLIC_OFFER_DELAY, the first one CYCLIC_OFFER_DELAY after entering it [PRS_SOMEIPSD_00411].
 *           Offers go by multicast. A failed send still moves the phase on.
 *           Timers are as precise as the call period; due times must be less than 2^31 ms away.
 *  @retval  SOMEIP_RES_OK      Every due action was done
 *  @retval  SOMEIP_RES_E_PARAM p_sd is NULL
 *  @retval  Other              Last send error, the other actions are still done */
someip_result_t SOMEIP_SD_MainFunction(INOUT someip_sd_t *p_sd, IN uint32_t now_ms);

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

FOOTER_CPP

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __SOMEIP_SD_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/
