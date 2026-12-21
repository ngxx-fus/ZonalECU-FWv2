/********************************************************************************************************************************
 * @file W5500_Test.c
 * @ingroup ZonalECU_FWv2
 * @brief Bring-up test of the W5500 driver + SOME/IP server against a laptop (CCU)
 * @details
 *      Polling only (no INTn). One task checks the driver step by step, then runs the SOME/IP "Light" service of
 *      the loopback demo over real UDP: the laptop plays the CCU client (someip_ccu.py).
 *      Laptop setup: Ethernet adapter with static IP 10.0.0.10 / 255.255.255.0.
 *      Built only for the front ECU (ZE_BUILD_FRONT_ECU_*_EN in FW-Config.h, see main/CMakeLists.txt): 10.0.0.30.
 *      @verbatim
 *      Step  API                           Pass when                             Laptop side
 *      ----  ----------------------------  ------------------------------------  -------------------------------
 *      1     ZE_W5500_Open                 err = 0                               -
 *      2     ZE_W5500_StatusRead           version = 0x04 (SPI wiring OK)        -
 *      3     MacGet / IPv4Get / GW / Mask  read back = written                   -
 *      4     StatusRead (loop 10 s)        link = 1                              cable in, adapter LED on
 *      5     -                             W5500 answers ping by itself          ping 10.0.0.30
 *      6     ZE_W5500_UDPOpen              socket 0 on UDP 30501                 -
 *      7     SOME/IP init + subscribe CCU  initial field NOTIFICATION sent       receive 0x8001 on UDP 30501
 *      loop  UDPRecvFrom -> ServerProcess  REQUEST answered (RESPONSE / ERROR)   send REQUEST to .30:30501
 *      loop  EventMainFunction             event 0x8002 every 2000 ms            receive 0x8002 on UDP 30501
 *      8     UDPOpenMulticast + UDPOpen    socket 1 = group 224.244.224.245:30490 (unicast blocked),
 *                                          socket 2 = unicast :30490 (same port)
 *      loop  UDPSendTo group (socket 1)    "ZECU MC #n" every 1000 ms, no ARP     receive on the group (mc_test.py)
 *      loop  UDPRecvFrom socket 1 / 2      each datagram logged with its socket  send to the group and to .30:30490
 *                                          socket 2 echoes back by unicast
 *      @endverbatim
 *      TEST_SD_EN = 1 (default): SOME/IP-SD replaces the static subscriber of step 7 and the text datagrams of
 *      step 8. The laptop runs FW-Common/scripts/sd_ccu_test.py, which finds the service, subscribes and checks it.
 *      @verbatim
 *      Step  API                           Pass when                             Laptop side
 *      ----  ----------------------------  ------------------------------------  -------------------------------
 *      9     SOMEIP_SD_Init                SD ready, service up                  -
 *      loop  SetLinkState (every 100 ms)   Offers start when the link is up      Offer on 224.244.224.245:30490
 *      loop  SOMEIP_SD_ProcessMessage      Find / Subscribe answered             send Find, Subscribe
 *      loop  SOMEIP_SD_MainFunction        one Offer per service every 1000 ms   -
 *      3 s   SetServiceState(Distance)     fake sensor ready: its Offers start    second service appears
 *      @endverbatim
 *      Two services, both on 10.0.0.30:30501, interface version 1: Light (0x1001) and Distance (0x1002, only the
 *      event 0x8002). Each has its own Offer, eventgroup and phase in SOME/IP-SD.
 *      @verbatim
 *      ID      kind                       payload in       payload out
 *      ------  -------------------------  ---------------  -----------------------
 *      0x0001  method SetBrightness       uint8 0..100     uint8 applied value
 *      0x0002  method GetBrightness       -                uint8 brightness
 *      0x8001  field notifier Brightness  -                uint8, sent on change
 *      0x8002  event Distance             -                uint16 mm, every 2000 ms
 *      @endverbatim
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h" /* IWYU pragma: keep (must be included before task.h) */
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "Comm/ESP-Logger/SysLog.h"
#include "Comm/ETH-W5500/W5500.h"
#include "SOME-IP/Core/SOMEIP_Header.h"
#include "SOME-IP/Core/SOMEIP_Types.h"
#include "SOME-IP/Event/SOMEIP_Event.h"
#include "SOME-IP/Serialization/SOMEIP_Serialization.h"
#include "SOME-IP/Server/SOMEIP_Server.h"
#include "SOME-IP_SD/SOMEIP_SD.h"
#include "W5500_Test.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

/* Address of this board, from the ECU selected in FW-Config.h */
#define TEST_IPV4                                                                                                                \
    {(uint8_t)(ZE_ETH_HOST_IP_ADDR >> 24U), (uint8_t)(ZE_ETH_HOST_IP_ADDR >> 16U), (uint8_t)(ZE_ETH_HOST_IP_ADDR >> 8U),         \
     (uint8_t)ZE_ETH_HOST_IP_ADDR}
#define TEST_IP_FMT               "%u.%u.%u.%u"
#define TEST_IP_ARGS              s_eth_cfg.ipv4[0], s_eth_cfg.ipv4[1], s_eth_cfg.ipv4[2], s_eth_cfg.ipv4[3]

#define TEST_TASK_STACK           (6144U)
#define TEST_TASK_PRIO            (5U)
#define TEST_SOCK                 (0U)
#define TEST_SOMEIP_PORT          (30501U)  /* W5500 (ZECU) and laptop (CCU) both use this UDP port */
#define TEST_LOOP_MS              (10U)
#define TEST_LINK_WAIT_MS         (10000U)
#define TEST_LINK_POLL_MS         (500U)
#define TEST_SPI_CLOCK_HZ         (20000000U)
#define TEST_FRAME_SIZE           (64U)     /* SOME/IP TX buffer: header 16 + small payload */
#define TEST_HEX_MAX              (32U)     /* Bytes printed per message */
#define TEST_HEX_CHARS            (3U)      /* "xx " per printed byte */
#define TEST_US_PER_MS            (1000)

#define MC_SOCK                   (1U)      /* Multicast socket: group datagrams only (UCASTB) */
#define UC_SOCK                   (2U)      /* Unicast socket on the same port */
#define MC_PORT                   (30490U)  /* SD_PORT, PRS_SOMEIPSD Table 6.1 */
#define MC_PERIOD_MS              (1000U)   /* One group datagram per second */
#define MC_TEXT_MAX               (48)      /* Characters of a payload printed in the log */
#define MC_TX_SIZE                (64U)

#define TEST_SD_EN                (1U)      /* 1 = SOME/IP-SD on sockets 1 / 2, 0 = static subscriber + multicast text test */
#define SD_LINK_POLL_MS           (100U)    /* Period of the link check given to SOMEIP_SD_SetLinkState() */
#define SD_TX_SIZE                (64U)     /* One SD message: SOMEIP_SD_OFFER_MSG_SIZE = 56 bytes */
#define SD_SUB_LEN                (4U)
#define SD_PEER_LEN               (4U)
#define SD_OFFER_TTL_S            (3U)
#define SD_INITIAL_MIN_MS         (10U)
#define SD_INITIAL_MAX_MS         (100U)
#define SD_REPETITION_BASE_MS     (100U)
#define SD_REPETITIONS_MAX        (3U)
#define SD_CYCLIC_OFFER_MS        (1000U)
#define SD_RESPONSE_MIN_MS        (10U)
#define SD_RESPONSE_MAX_MS        (50U)
#define SD_SENSOR_START_MS        (3000U)   /* Fake sensor start-up time: the Distance service is offered after it */

#define DEMO_SERVICE_ID           (0x1001U) /* Light: brightness */
#define DEMO_DIST_SERVICE_ID      (0x1002U) /* Distance: fake sensor */
#define DEMO_INSTANCE_ID          (0x0001U) /* Front ECU */
#define DEMO_EVENTGROUP_ID        (0x0001U)
#define DEMO_INTERFACE_VERSION    (1U)
#define DEMO_METHOD_SET           (0x0001U)
#define DEMO_METHOD_GET           (0x0002U)
#define DEMO_EVENT_BRIGHTNESS     (0x8001U)
#define DEMO_EVENT_DISTANCE       (0x8002U)
#define DEMO_DISTANCE_CYCLE_MS    (2000U)
#define DEMO_BRIGHTNESS_MAX       (100U)
#define DEMO_E_OUT_OF_RANGE       (0x20U)   /* Service specific Return Code (0x20..0x5E) */
#define DEMO_DISTANCE_BASE_MM     (500U)    /* Fake sensor: 500..690 mm, +10 mm per second */
#define DEMO_DISTANCE_STEP_MM     (10U)
#define DEMO_DISTANCE_STEPS       (20U)
#define DEMO_SUB_LEN              (4U)

/* PRIVATE TYPES *****************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief State of both services, passed as p_ctx to every callback */
typedef struct st_demo_app {
    uint16_t distance_mm;
    uint8_t  brightness;
    bool     is_brightness_changed; /* Set by SetBrightness, the main loop then sends the notification */
} demo_app_t;

/* PRIVATE FUNCTION PROTOTYPES ***************************************************************************************************
 ********************************************************************************************************************************/

static someip_return_code_t prv_on_set_brightness(IN someip_message_t *p_request, INOUT someip_ser_cursor_t *p_response,
                                                  INOUT void *p_ctx);
static someip_return_code_t prv_on_get_brightness(IN someip_message_t *p_request, INOUT someip_ser_cursor_t *p_response,
                                                  INOUT void *p_ctx);
static someip_result_t prv_ser_brightness(INOUT someip_ser_cursor_t *p_payload, INOUT void *p_ctx);
static someip_result_t prv_ser_distance  (INOUT someip_ser_cursor_t *p_payload, INOUT void *p_ctx);

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief Laptop = CCU (set the laptop Ethernet adapter to this static IP). Static subscriber, only when TEST_SD_EN = 0 */
static const someip_endpoint_t s_ccu = {
    .transport = SOMEIP_TRANSPORT_UDP,
    .ipv4      = {10U, 0U, 0U, 10U},
    .port      = TEST_SOMEIP_PORT,
};

/** @brief   Driver configuration: default pins of the target (W5500.h), 2 KB per socket, polling (irq_cb = NULL)
 *  @details max_xfer_bytes = one full datagram per BytesWrite / BytesRead. is_dma_en is required by UDPSendTo / UDPRecvFrom.
 *           is_phy_forced = 0: PHY mode from the PMODE pins (auto on most modules). */
static const ze_w5500_cfg_t s_eth_cfg = {
    .spi = {
        .clock_hz        = TEST_SPI_CLOCK_HZ,
        .max_xfer_bytes  = ZE_W5500_UDP_MAX_SIZE,
        .lock_timeout_us = ZE_SPI_LOCK_TIMEOUT_US,
        .host_id         = (int32_t)SPI2_HOST,
        .pin_sclk        = ZE_W5500_PIN_SCLK,
        .pin_mosi        = ZE_W5500_PIN_MOSI,
        .pin_miso        = ZE_W5500_PIN_MISO,
        .pin_cs          = ZE_W5500_PIN_CS,
        .mode            = (uint8_t)ZE_SPI_MODE_0,
        .addr_bits       = ZE_W5500_SPI_ADDR_BITS,
        .is_dma_en       = 1U,
    },
    .irq_cb        = NULL,
    .p_irq_ctx     = NULL,
    .mac           = ZE_ETH_MAC_ARRAY,
    .ipv4          = TEST_IPV4,
    .gateway       = {10U, 0U, 0U, 1U},
    .subnet_mask   = {255U, 255U, 255U, 0U},
    .sock_tx_kb    = {2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U},
    .sock_rx_kb    = {2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U},
    .int_level     = 0U,
    .ir_mask       = 0U,
    .sn_imr        = (uint8_t)ZE_W5500_SN_IR_RECV | (uint8_t)ZE_W5500_SN_IR_SEND_OK | (uint8_t)ZE_W5500_SN_IR_TIMEOUT,
    .is_phy_forced = 0U,
    .phy_opmdc     = (uint8_t)ZE_W5500_OPMDC_ALL_AUTO,
    .pin_rst       = ZE_W5500_PIN_RST,
    .pin_int       = ZE_W5500_PIN_INT,
};

static ze_w5500_ctrl_t s_eth;

/* DMA buffers: static = internal DRAM, aligned for ZE_SPI_BytesWrite / BytesRead.
 * The server and the publisher build their message in their own TX buffer and give that same buffer to
 * prv_udp_send(), so both TX buffers go straight to UDPSendTo without a copy. */
static uint8_t s_rx_buf[ZE_W5500_UDP_MAX_SIZE] __attribute__((aligned(4)));
static uint8_t s_server_tx[TEST_FRAME_SIZE] __attribute__((aligned(4)));
static uint8_t s_event_tx[TEST_FRAME_SIZE] __attribute__((aligned(4)));

/** @brief Methods of the Light service, used by SOMEIP_CheckHeader() */
static const someip_method_cfg_t s_light_methods[] = {
    {.method_id = DEMO_METHOD_SET, .expected_type = SOMEIP_MT_REQUEST},
    {.method_id = DEMO_METHOD_GET, .expected_type = SOMEIP_MT_REQUEST},
};

static const someip_service_cfg_t s_services[] = {
    {
        .p_methods         = s_light_methods,
        .method_len        = (uint16_t)(sizeof(s_light_methods) / sizeof(s_light_methods[0])),
        .service_id        = DEMO_SERVICE_ID,
        .interface_version = DEMO_INTERFACE_VERSION,
    },
};

/** @brief Application function of every method */
static const someip_handler_cfg_t s_handlers[] = {
    {.handler = prv_on_set_brightness, .service_id = DEMO_SERVICE_ID, .method_id = DEMO_METHOD_SET, .use_error_message = 0U},
    {.handler = prv_on_get_brightness, .service_id = DEMO_SERVICE_ID, .method_id = DEMO_METHOD_GET, .use_error_message = 0U},
};

/** @brief Events of both services */
static const someip_event_cfg_t s_events[] = {
    {
        .serialize         = prv_ser_brightness,
        .cycle_ms          = 0U,
        .service_id        = DEMO_SERVICE_ID,
        .event_id          = DEMO_EVENT_BRIGHTNESS,
        .interface_version = DEMO_INTERFACE_VERSION,
        .is_field          = 1U,
        .session_active    = 1U,
    },
    {
        .serialize         = prv_ser_distance,
        .cycle_ms          = DEMO_DISTANCE_CYCLE_MS,
        .service_id        = DEMO_DIST_SERVICE_ID,
        .event_id          = DEMO_EVENT_DISTANCE,
        .interface_version = DEMO_INTERFACE_VERSION,
        .is_field          = 0U,
        .session_active    = 1U,
    },
};

#define DEMO_EVENT_LEN    (sizeof(s_events) / sizeof(s_events[0]))

static someip_event_state_t s_event_states[DEMO_EVENT_LEN];
static someip_subscriber_t s_subscribers[DEMO_SUB_LEN];
static someip_server_t s_server;
static someip_publisher_t s_publisher;
static demo_app_t s_app = {
    .distance_mm           = DEMO_DISTANCE_BASE_MM,
    .brightness            = 0U,
    .is_brightness_changed = false,
};

/** @brief SD multicast group (SD_MULTICAST_IP is project configuration, this value is the common choice) */
static const uint8_t s_mc_group[ZE_W5500_IPV4_SIZE] = {224U, 244U, 224U, 245U};

static uint8_t s_mc_tx[MC_TX_SIZE] __attribute__((aligned(4)));
static bool s_is_mc_ready = false; /* Socket 1 opened */
static bool s_is_uc_ready = false; /* Socket 2 opened */
static uint32_t s_mc_count = 0U;   /* Group datagrams sent */
static uint32_t s_mc_last_ms = 0U; /* Time of the last group datagram */

/** @brief Index of each service in s_sd_services and s_sd_states, used by SOMEIP_SD_SetServiceState() */
enum e_sd_service_idx {
    SD_IDX_LIGHT    = 0,
    SD_IDX_DISTANCE = 1,
};

/** @brief Eventgroup 0x0001 of each service. The ID is only unique inside its service, so both can use 0x0001 */
static const someip_event_id_t s_sd_light_events[] = {DEMO_EVENT_BRIGHTNESS};
static const someip_event_id_t s_sd_distance_events[] = {DEMO_EVENT_DISTANCE};

static const someip_sd_eventgroup_cfg_t s_sd_light_eventgroups[] = {
    {.p_event_ids = s_sd_light_events, .event_len = 1U, .eventgroup_id = DEMO_EVENTGROUP_ID},
};

static const someip_sd_eventgroup_cfg_t s_sd_distance_eventgroups[] = {
    {.p_event_ids = s_sd_distance_events, .event_len = 1U, .eventgroup_id = DEMO_EVENTGROUP_ID},
};

/** @brief Services offered by SD, both at the address of socket 0 (same IP as s_eth_cfg). Order: e_sd_service_idx */
static const someip_sd_service_cfg_t s_sd_services[] = {
    [SD_IDX_LIGHT] = {
        .p_eventgroups  = s_sd_light_eventgroups,
        .endpoint       = {.transport = SOMEIP_TRANSPORT_UDP, .ipv4 = TEST_IPV4, .port = TEST_SOMEIP_PORT},
        .minor_version  = 0U,
        .offer_ttl_s    = SD_OFFER_TTL_S,
        .service_id     = DEMO_SERVICE_ID,
        .instance_id    = DEMO_INSTANCE_ID,
        .eventgroup_len = 1U,
        .major_version  = DEMO_INTERFACE_VERSION,
    },
    [SD_IDX_DISTANCE] = {
        .p_eventgroups  = s_sd_distance_eventgroups,
        .endpoint       = {.transport = SOMEIP_TRANSPORT_UDP, .ipv4 = TEST_IPV4, .port = TEST_SOMEIP_PORT},
        .minor_version  = 0U,
        .offer_ttl_s    = SD_OFFER_TTL_S,
        .service_id     = DEMO_DIST_SERVICE_ID,
        .instance_id    = DEMO_INSTANCE_ID,
        .eventgroup_len = 1U,
        .major_version  = DEMO_INTERFACE_VERSION,
    },
};

#define SD_SERVICE_LEN    (sizeof(s_sd_services) / sizeof(s_sd_services[0]))

static someip_sd_service_state_t s_sd_states[SD_SERVICE_LEN];
static someip_sd_subscription_t s_sd_subs[SD_SUB_LEN];
static someip_sd_peer_t s_sd_peers[SD_PEER_LEN];
static someip_sd_t s_sd;
static uint8_t s_sd_tx[SD_TX_SIZE] __attribute__((aligned(4)));
static bool s_is_sd_ready = false;      /* SOMEIP_SD_Init done and both sockets open */
static bool s_is_sensor_ready = false;  /* Distance service reported to SD */
static uint32_t s_sd_link_last_ms = 0U; /* Time of the last link check */
static uint32_t s_sd_start_ms = 0U;     /* Time SD started, the fake sensor counts from here */

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Short name of an error code, to read the log without the error table
 *  @param   err Error code
 *  @return  Constant string */
static const char *prv_err_str(in ze_err_t err) {
    /* int: the W5500 codes belong to ze_w5500_err_t, not to ze_err_t */
    switch ((int)err) {
        case ZE_OK:
            return "OK";
        case ZE_ERR_INVALID_ARG:
            return "INVALID_ARG";
        case ZE_ERR_INVALID_STATE:
            return "INVALID_STATE";
        case ZE_ERR_INVALID_SIZE:
            return "INVALID_SIZE";
        case ZE_ERR_TIMEOUT:
            return "TIMEOUT";
        case ZE_ERR_NOT_SUPPORTED:
            return "NOT_SUPPORTED";
        case ZE_ERR_ALREADY_OPENED:
            return "ALREADY_OPENED";
        case ZE_ERR_NOT_OPENED:
            return "NOT_OPENED";
        case ZE_W5500_ERR_VERSION:
            return "W5500_VERSION (no chip / SPI wiring)";
        case ZE_W5500_ERR_LINK:
            return "W5500_LINK (no cable)";
        case ZE_W5500_ERR_BUF_SIZE:
            return "W5500_BUF_SIZE";
        case ZE_W5500_ERR_SOCK:
            return "W5500_SOCK";
        default:
            return "OTHER";
    }
}

/** @brief   Log one step result
 *  @param   p_step Step name
 *  @param   err    Result of the step
 *  @return  err, so the caller can test it */
static ze_err_t prv_step_log(in char ro_ptr p_step, in ze_err_t err) {
    /* PASS / FAIL in one line */
    if (ZE_OK == err) {
       ZE_LOGI("[PASS] %s", p_step);
    } else {
       ZE_LOGE("[FAIL] %s -> 0x%X %s", p_step, (unsigned int)err, prv_err_str(err));
    }

    /* Forward */
    return err;
}

/** @brief   Log one SOME/IP message: decoded header, then the bytes in hex
 *  @param   p_dir  "RX <-" or "TX ->"
 *  @param   p_peer Other side of the message
 *  @param   p_msg  Message (header + payload)
 *  @param   len    Number of bytes in p_msg */
static void prv_msg_log(in char ro_ptr p_dir, in someip_endpoint_t ro_ptr p_peer, in uint8_t ro_ptr p_msg, in uint32_t len) {
    char line[(TEST_HEX_MAX * TEST_HEX_CHARS) + 1U];
    someip_header_t hdr;
    uint32_t idx = 0U;
    uint32_t pos = 0U;

    /* Header fields, the most useful part to read */
    if (SOMEIP_RES_OK == SOMEIP_HeaderDecode(p_msg, len, &hdr)) {
        ZE_LOGI("%s %u.%u.%u.%u:%u  srv=0x%04X id=0x%04X client=0x%04X session=0x%04X type=0x%02X rc=0x%02X len=%lu", p_dir,
                p_peer->ipv4[0], p_peer->ipv4[1], p_peer->ipv4[2], p_peer->ipv4[3], p_peer->port, hdr.service_id, hdr.method_id,
                hdr.client_id, hdr.session_id, hdr.message_type, hdr.return_code, (unsigned long)len);
    } else {
        ZE_LOGW("%s %u.%u.%u.%u:%u  %lu bytes, not a SOME/IP header", p_dir, p_peer->ipv4[0], p_peer->ipv4[1], p_peer->ipv4[2],
                p_peer->ipv4[3], p_peer->port, (unsigned long)len);
    }

    /* Raw bytes: three characters per byte */
    line[0] = '\0';
    for (idx = 0U; (idx < len) && (idx < TEST_HEX_MAX); ++idx) {
        (void)snprintf(&line[pos], sizeof(line) - pos, "%02X ", p_msg[idx]);
        pos += TEST_HEX_CHARS;
    }
   ZE_LOGI("      %s%s", line, (len > TEST_HEX_MAX) ? "..." : "");
}

/** @brief   Short name of a SOME/IP result
 *  @param   res Result
 *  @return  Constant string */
static const char *prv_res_str(in someip_result_t res) {
    switch (res) {
        case SOMEIP_RES_OK:
            return "OK";
        case SOMEIP_RES_E_PARAM:
            return "E_PARAM";
        case SOMEIP_RES_E_SHORT_INPUT:
            return "E_SHORT_INPUT";
        case SOMEIP_RES_E_NO_SPACE:
            return "E_NO_SPACE";
        case SOMEIP_RES_E_MALFORMED:
            return "E_MALFORMED";
        case SOMEIP_RES_E_NOT_FOUND:
            return "E_NOT_FOUND";
        case SOMEIP_RES_E_TRANSPORT:
            return "E_TRANSPORT (UDPSendTo failed)";
        default:
            return "OTHER";
    }
}

/** @brief   Steps 1..2: open the driver and check the chip version
 *  @return  ZE_OK if the chip answers */
static ze_err_t prv_test_open(void) {
    ze_w5500_status_t st;
    ze_err_t err = prv_step_log("1. ZE_W5500_Open", ZE_W5500_Open(&s_eth, &s_eth_cfg));

    /* Nothing else can run */
    if (ZE_OK != err) {
        ZE_LOGE("   check: 3V3/GND, SCLK=%d MOSI=%d MISO=%d CS=%d, W5500 module powered", ZE_W5500_PIN_SCLK, ZE_W5500_PIN_MOSI,
                ZE_W5500_PIN_MISO, ZE_W5500_PIN_CS);
        /* Report */
        return err;
    }

    err = prv_step_log("2. ZE_W5500_StatusRead", ZE_W5500_StatusRead(&s_eth, &st));

    /* Version 0x04 = SPI frames are read correctly */
    if (ZE_OK == err) {
       ZE_LOGI("   version=0x%02X (expect 0x%02X) phycfgr=0x%02X ir=0x%02X sir=0x%02X", st.version, ZE_W5500_VERSION, st.phycfgr,
                st.ir, st.sir);
    }

    /* Result */
    return err;
}

/** @brief   Step 3: read the addresses back from the chip and compare with the configuration
 *  @return  ZE_OK if every value matches */
static ze_err_t prv_test_addr(void) {
    uint8_t mac[ZE_W5500_MAC_SIZE] = {0};
    uint8_t ip[ZE_W5500_IPV4_SIZE] = {0};
    uint8_t gw[ZE_W5500_IPV4_SIZE] = {0};
    uint8_t mask[ZE_W5500_IPV4_SIZE] = {0};
    ze_err_t err = ZE_W5500_MacGet(&s_eth, mac);

    /* Each read only if the previous one worked */
    if (ZE_OK == err) {
        err = ZE_W5500_IPv4Get(&s_eth, ip);
    }
    if (ZE_OK == err) {
        err = ZE_W5500_IPv4GWGet(&s_eth, gw);
    }
    if (ZE_OK == err) {
        err = ZE_W5500_IPv4SubNetMaskGet(&s_eth, mask);
    }

    /* SPI failed */
    if (ZE_OK != err) {
        /* Report */
        return prv_step_log("3. Mac/IPv4/GW/Mask Get", err);
    }

   ZE_LOGI("   MAC  %02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
   ZE_LOGI("   IP   %u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
   ZE_LOGI("   GW   %u.%u.%u.%u", gw[0], gw[1], gw[2], gw[3]);
   ZE_LOGI("   MASK %u.%u.%u.%u", mask[0], mask[1], mask[2], mask[3]);

    /* Written by Open, read back now: a difference = SPI write or read problem */
    if ((0 != memcmp(mac, s_eth_cfg.mac, sizeof(mac))) || (0 != memcmp(ip, s_eth_cfg.ipv4, sizeof(ip))) ||
        (0 != memcmp(gw, s_eth_cfg.gateway, sizeof(gw))) || (0 != memcmp(mask, s_eth_cfg.subnet_mask, sizeof(mask)))) {
        err = ZE_ERR_INVALID_STATE;
    }

    /* Result */
    return prv_step_log("3. Mac/IPv4/GW/Mask read back = cfg", err);
}

/** @brief   Step 4: wait for the cable, log speed and duplex
 *  @return  ZE_OK when the link is up, ZE_W5500_ERR_LINK after TEST_LINK_WAIT_MS */
static ze_err_t prv_test_link(void) {
    ze_w5500_status_t st;
    uint32_t waited_ms = 0U;
    ze_err_t err = ZE_W5500_StatusRead(&s_eth, &st);

   ZE_LOGI("4. Waiting for link (plug the cable, max %u s)...", (unsigned int)(TEST_LINK_WAIT_MS / 1000U));

    /* Poll every 500 ms */
    while ((ZE_OK == err) && (0U == st.is_link_up) && (waited_ms < TEST_LINK_WAIT_MS)) {
       vTaskDelay(pdMS_TO_TICKS(TEST_LINK_POLL_MS));
        waited_ms += TEST_LINK_POLL_MS;
        err = ZE_W5500_StatusRead(&s_eth, &st);
    }

    /* Link up: show what the PHY negotiated */
    if ((ZE_OK == err) && (0U != st.is_link_up)) {
       ZE_LOGI("   link UP, %s, %s duplex", (0U != st.is_100m) ? "100 Mbps" : "10 Mbps",
                (0U != st.is_full_duplex) ? "full" : "half");
    } else if (ZE_OK == err) {
        err = ZE_W5500_ERR_LINK;
    }

    /* Result */
    return prv_step_log("4. Link", err);
}

/** @brief   Transport of the SOME/IP server and publisher: one message = one UDP datagram
 *  @note    p_msg is s_server_tx or s_event_tx (static, aligned), so it can go to the DMA without a copy.
 *  @param   p_peer  Destination: sender of the request, or a subscriber
 *  @param   p_msg   Header + payload
 *  @param   msg_len Number of bytes in p_msg
 *  @param   p_ctx   Unused (s_app)
 *  @retval  SOMEIP_RES_OK          Datagram sent (SEND_OK)
 *  @retval  SOMEIP_RES_E_TRANSPORT Not UDP, or UDPSendTo failed */
static someip_result_t prv_udp_send(IN someip_endpoint_t *p_peer, IN uint8_t *p_msg, IN uint32_t msg_len, INOUT void *p_ctx) {
    ze_err_t err = ZE_OK;

    (void)p_ctx;

    /* Only UDP is wired to the W5500 socket */
    if (SOMEIP_TRANSPORT_UDP != p_peer->transport) {
        /* Report */
        return SOMEIP_RES_E_TRANSPORT;
    }

   prv_msg_log("TX ->", p_peer, p_msg, msg_len);
    err = ZE_W5500_UDPSendTo(&s_eth, TEST_SOCK, p_peer->ipv4, p_peer->port, p_msg, (ze_size_t)msg_len);

    /* TIMEOUT = no ARP reply (laptop IP) or no SEND_OK, LINK = cable out */
    if (ZE_OK != err) {
       ZE_LOGE("      UDPSendTo -> 0x%X %s", (unsigned int)err, prv_err_str(err));

        /* Report */
        return SOMEIP_RES_E_TRANSPORT;
    }

    /* Sent */
    return SOMEIP_RES_OK;
}

/** @brief Method SetBrightness: in uint8 0..100, out uint8 applied value */
static someip_return_code_t prv_on_set_brightness(IN someip_message_t *p_request, INOUT someip_ser_cursor_t *p_response,
                                                  INOUT void *p_ctx) {
    demo_app_t *p_app = (demo_app_t *)p_ctx;
    someip_deser_cursor_t reader;
    uint8_t level = 0U;

    (void)SOMEIP_DeserInit(&reader, p_request->p_payload, p_request->payload_len, (uint32_t)SOMEIP_OFS_PAYLOAD,
                           SOMEIP_BYTE_ORDER_BIG_ENDIAN);

    /* Payload must hold one uint8 */
    if (SOMEIP_RES_OK != SOMEIP_DeserReadU8(&reader, &level)) {
       ZE_LOGW("      SetBrightness: empty payload -> E_MALFORMED_MESSAGE");

        /* Server answers with ERROR E_MALFORMED_MESSAGE */
        return SOMEIP_E_MALFORMED_MESSAGE;
    }

    /* Value outside 0..100: keep the old value and tell the client why */
    if (DEMO_BRIGHTNESS_MAX < level) {
       ZE_LOGW("      SetBrightness(%u) rejected, out of range", level);
        (void)SOMEIP_SerWriteU8(p_response, p_app->brightness);

        /* Application error carried by the RESPONSE */
        return DEMO_E_OUT_OF_RANGE;
    }

    /* Notify only when the value really changes (update on change) */
    if (level != p_app->brightness) {
        p_app->brightness = level;
        p_app->is_brightness_changed = true;
    }

   ZE_LOGI("      SetBrightness(%u) applied", level);
    (void)SOMEIP_SerWriteU8(p_response, p_app->brightness);

    /* Success */
    return SOMEIP_E_OK;
}

/** @brief Method GetBrightness (getter of the field): out uint8 */
static someip_return_code_t prv_on_get_brightness(IN someip_message_t *p_request, INOUT someip_ser_cursor_t *p_response,
                                                  INOUT void *p_ctx) {
    (void)p_request;
   ZE_LOGI("      GetBrightness() -> %u", ((demo_app_t *)p_ctx)->brightness);

    /* Getter and notifier use the same serialize function, so they always send the same value */
    return (SOMEIP_RES_OK == prv_ser_brightness(p_response, p_ctx)) ? SOMEIP_E_OK : SOMEIP_E_NOT_OK;
}

/** @brief Payload of the Brightness field: uint8 */
static someip_result_t prv_ser_brightness(INOUT someip_ser_cursor_t *p_payload, INOUT void *p_ctx) {
    /* Write the current value */
    return SOMEIP_SerWriteU8(p_payload, ((demo_app_t *)p_ctx)->brightness);
}

/** @brief Payload of the Distance event: uint16 in mm */
static someip_result_t prv_ser_distance(INOUT someip_ser_cursor_t *p_payload, INOUT void *p_ctx) {
    /* Write the current value */
    return SOMEIP_SerWriteU16(p_payload, ((demo_app_t *)p_ctx)->distance_mm);
}

/** @brief   Step 6: open the UDP socket on the SOME/IP port
 *  @return  ZE_OK if the socket is open */
static ze_err_t prv_test_udp(void) {
    ze_err_t err = prv_step_log("6. ZE_W5500_UDPOpen", ZE_W5500_UDPOpen(&s_eth, TEST_SOCK, TEST_SOMEIP_PORT));

    /* Socket ready: the chip now stores every datagram sent to port 30501 */
    if (ZE_OK == err) {
       ZE_LOGI("   socket %u listens on " TEST_IP_FMT ":%u", TEST_SOCK, TEST_IP_ARGS, TEST_SOMEIP_PORT);
    }

    /* Result */
    return err;
}

/** @brief   Step 7: start the server and the publisher, subscribe the laptop (CCU) to both events
 *  @return  SOMEIP_RES_OK if the server and the publisher run (a failed initial notification is only logged) */
static someip_result_t prv_test_someip(void) {
    someip_server_cfg_t server_cfg = {
        .p_services  = s_services,
        .p_handlers  = s_handlers,
        .p_tx_buf    = s_server_tx,
        .send        = prv_udp_send,
        .p_ctx       = &s_app,
        .tx_buf_size = TEST_FRAME_SIZE,
        .service_len = (uint16_t)(sizeof(s_services) / sizeof(s_services[0])),
        .handler_len = (uint16_t)(sizeof(s_handlers) / sizeof(s_handlers[0])),
    };
    someip_publisher_cfg_t pub_cfg = {
        .p_events    = s_events,
        .p_states    = s_event_states,
        .p_subs      = s_subscribers,
        .p_tx_buf    = s_event_tx,
        .send        = prv_udp_send,
        .p_ctx       = &s_app,
        .tx_buf_size = TEST_FRAME_SIZE,
        .event_len   = (uint16_t)DEMO_EVENT_LEN,
        .sub_len     = (uint16_t)DEMO_SUB_LEN,
    };
    someip_result_t res = SOMEIP_ServerInit(&s_server, &server_cfg);

    /* Server configuration rejected */
    if (SOMEIP_RES_OK != res) {
       ZE_LOGE("[FAIL] 7. SOMEIP_ServerInit -> %d %s", res, prv_res_str(res));

        /* Report */
        return res;
    }

    res = SOMEIP_PublisherInit(&s_publisher, &pub_cfg);

    /* Publisher configuration rejected */
    if (SOMEIP_RES_OK != res) {
       ZE_LOGE("[FAIL] 7. SOMEIP_PublisherInit -> %d %s", res, prv_res_str(res));

        /* Report */
        return res;
    }

    /* With SD the laptop subscribes by itself: no static subscriber */
    if (0U != TEST_SD_EN) {
       ZE_LOGI("[PASS] 7. SOME/IP server + publisher ready, subscribers come from SD");

        /* Ready */
        return SOMEIP_RES_OK;
    }

    /* Field: the current value is sent right away [PRS_SOMEIP_00909] */
   ZE_LOGI("7. Subscribe CCU to field 0x8001 -> initial NOTIFICATION");
    res = SOMEIP_EventSubscribe(&s_publisher, DEMO_SERVICE_ID, DEMO_EVENT_BRIGHTNESS, &s_ccu);
    if (SOMEIP_RES_OK != res) {
        /* Still subscribed when only the send failed (laptop not ready yet) */
       ZE_LOGW("   subscribe 0x8001 -> %d %s", res, prv_res_str(res));
    }

    /* Event: nothing is sent now, SOMEIP_EventMainFunction() sends it every 2 s */
   ZE_LOGI("7. Subscribe CCU to event 0x8002 (cyclic %u ms)", DEMO_DISTANCE_CYCLE_MS);
    res = SOMEIP_EventSubscribe(&s_publisher, DEMO_DIST_SERVICE_ID, DEMO_EVENT_DISTANCE, &s_ccu);
    if (SOMEIP_RES_OK != res) {
       ZE_LOGW("   subscribe 0x8002 -> %d %s", res, prv_res_str(res));
    }

   ZE_LOGI("[PASS] 7. SOME/IP server + publisher ready");

    /* The service runs even if the laptop was not there for the initial value */
    return SOMEIP_RES_OK;
}

/** @brief   Give every waiting datagram to the SOME/IP server */
static void prv_rx_poll(void) {
    someip_endpoint_t peer = {
        .transport = SOMEIP_TRANSPORT_UDP,
        .ipv4      = {0U},
        .port      = 0U,
    };
    someip_result_t res = SOMEIP_RES_OK;
    ze_size_t len = 0U;
    ze_err_t err = ZE_OK;

    do {
        err = ZE_W5500_UDPRecvFrom(&s_eth, TEST_SOCK, peer.ipv4, &peer.port, s_rx_buf, sizeof(s_rx_buf), &len);

        /* One datagram: the server checks it, calls the handler and sends the answer back to peer */
        if ((ZE_OK == err) && (0U != len)) {
           prv_msg_log("RX <-", &peer, s_rx_buf, (uint32_t)len);
            res = SOMEIP_ServerProcess(&s_server, &peer, s_rx_buf, (uint32_t)len);

            /* Dropped or not answered (an ERROR answer is still OK) */
            if (SOMEIP_RES_OK != res) {
               ZE_LOGW("      ServerProcess -> %d %s", res, prv_res_str(res));
            }
        } else if (ZE_OK != err) {
           ZE_LOGE("RX -> 0x%X %s", (unsigned int)err, prv_err_str(err));

            /* RX buffer not consistent: the only way back is to reopen the socket */
            if (ZE_ERR_INVALID_STATE == err) {
                (void)prv_step_log("   reopen socket", ZE_W5500_UDPOpen(&s_eth, TEST_SOCK, TEST_SOMEIP_PORT));
            }
        }
        /* Stop when empty (len = 0) or on an error */
    } while ((ZE_OK == err) && (0U != len));
}

/** @brief   Step 8: open the multicast socket and the unicast socket on the same port
 *  @details A failure only disables that socket in the loop: the SOME/IP test keeps running. */
static void prv_test_mcast(void) {
    ze_err_t err = ZE_W5500_UDPOpenMulticast(&s_eth, MC_SOCK, MC_PORT, s_mc_group, 1U);

    s_is_mc_ready = (ZE_OK == prv_step_log("8a. UDPOpenMulticast (socket 1, UCASTB)", err));

    /* Group socket ready: the chip has sent the IGMP Join */
    if (s_is_mc_ready) {
        ZE_LOGI("   socket %u joined %u.%u.%u.%u:%u, MAC 01:00:5E:%02X:%02X:%02X", MC_SOCK, s_mc_group[0], s_mc_group[1],
                s_mc_group[2], s_mc_group[3], MC_PORT, (unsigned int)(s_mc_group[1] & 0x7FU), s_mc_group[2], s_mc_group[3]);
    }

    /* Same port as socket 1: does the W5500 accept it? */
    err = ZE_W5500_UDPOpen(&s_eth, UC_SOCK, MC_PORT);
    s_is_uc_ready = (ZE_OK == prv_step_log("8b. UDPOpen (socket 2, same port 30490)", err));

    /* Unicast socket ready */
    if (s_is_uc_ready) {
       ZE_LOGI("   socket %u listens on " TEST_IP_FMT ":%u", UC_SOCK, TEST_IP_ARGS, MC_PORT);
    }
}

/** @brief   Send "ZECU MC #n" to the group every MC_PERIOD_MS, log the SEND time (no ARP = well under 1 ms)
 *  @param   now_ms Current time in milliseconds */
static void prv_mc_send(in uint32_t now_ms) {
    int64_t start_us = 0;
    int text_len = 0;
    ze_err_t err = ZE_OK;

    /* Socket missing, or not yet time */
    if ((!s_is_mc_ready) || ((now_ms - s_mc_last_ms) < MC_PERIOD_MS)) {
        /* Nothing to do */
        return;
    }

    s_mc_last_ms = now_ms;
    ++s_mc_count;
    text_len = snprintf((char *)s_mc_tx, sizeof(s_mc_tx), "ZECU MC #%lu", (unsigned long)s_mc_count);
    start_us = esp_timer_get_time();
    err = ZE_W5500_UDPSendTo(&s_eth, MC_SOCK, s_mc_group, MC_PORT, s_mc_tx, (ze_size_t)text_len);

    /* SEND_OK or the reason it failed (TIMEOUT here would mean the chip tried ARP) */
    if (ZE_OK == err) {
       ZE_LOGI("[MC sock%u] -> %u.%u.%u.%u:%u \"%s\" (%lld us)", MC_SOCK, s_mc_group[0], s_mc_group[1], s_mc_group[2],
                s_mc_group[3], MC_PORT, (char *)s_mc_tx, (long long)(esp_timer_get_time() - start_us));
    } else {
       ZE_LOGE("[MC sock%u] -> group failed 0x%X %s (%lld us)", MC_SOCK, (unsigned int)err, prv_err_str(err),
                (long long)(esp_timer_get_time() - start_us));
    }
}

/** @brief   Log every datagram waiting in one socket; on the unicast socket echo it back to the sender
 *  @param   sock_idx MC_SOCK or UC_SOCK
 *  @param   p_tag    "MC" or "UC", printed in the log */
static void prv_mc_poll(in uint8_t sock_idx, in char ro_ptr p_tag) {
    uint8_t src_ip[ZE_W5500_IPV4_SIZE] = {0U};
    uint16_t src_port = 0U;
    ze_size_t len = 0U;
    int text_len = 0;
    ze_err_t err = ZE_OK;

    do {
        err = ZE_W5500_UDPRecvFrom(&s_eth, sock_idx, src_ip, &src_port, s_rx_buf, sizeof(s_rx_buf), &len);

        /* One datagram: the socket it arrived on tells multicast from unicast */
        if ((ZE_OK == err) && (0U != len)) {
            ZE_LOGI("[%s sock%u] <- %u.%u.%u.%u:%u len=%u \"%.*s\"", p_tag, sock_idx, src_ip[0], src_ip[1], src_ip[2], src_ip[3],
                    src_port, (unsigned int)len, ((int)len < MC_TEXT_MAX) ? (int)len : MC_TEXT_MAX, (char *)s_rx_buf);

            /* Unicast socket: answer by unicast from port 30490, like a SubscribeAck would */
            if (UC_SOCK == sock_idx) {
                text_len = snprintf((char *)s_mc_tx, sizeof(s_mc_tx), "ZECU UC echo %.*s",
                                    ((int)len < MC_TEXT_MAX) ? (int)len : MC_TEXT_MAX, (char *)s_rx_buf);
                text_len = (text_len < (int)sizeof(s_mc_tx)) ? text_len : ((int)sizeof(s_mc_tx) - 1);
                err = ZE_W5500_UDPSendTo(&s_eth, UC_SOCK, src_ip, src_port, s_mc_tx, (ze_size_t)text_len);
                (void)prv_step_log("   UC echo", err);
            }
        } else if (ZE_OK != err) {
           ZE_LOGE("[%s sock%u] RX -> 0x%X %s", p_tag, sock_idx, (unsigned int)err, prv_err_str(err));
        }
        /* Stop when empty (len = 0) or on an error */
    } while ((ZE_OK == err) && (0U != len));
}

/** @brief   Transport of SOME/IP-SD: the destination selects the socket, both send from port 30490
 *  @note    Group: socket 1. Unicast must use socket 2, or Sn_DIPR of the multicast socket would lose the group.
 *  @param   p_peer  Multicast group, or SD endpoint of the client
 *  @param   p_msg   Header + payload (s_sd_tx: static, aligned)
 *  @param   msg_len Number of bytes in p_msg
 *  @param   p_ctx   Unused
 *  @retval  SOMEIP_RES_OK          Datagram sent (SEND_OK)
 *  @retval  SOMEIP_RES_E_TRANSPORT UDPSendTo failed */
static someip_result_t prv_sd_send(IN someip_endpoint_t *p_peer, IN uint8_t *p_msg, IN uint32_t msg_len, INOUT void *p_ctx) {
    uint8_t sock_idx = (0 == memcmp(p_peer->ipv4, s_mc_group, sizeof(s_mc_group))) ? (uint8_t)MC_SOCK : (uint8_t)UC_SOCK;
    ze_err_t err = ZE_OK;

    (void)p_ctx;
   prv_msg_log((MC_SOCK == sock_idx) ? "SD MC ->" : "SD UC ->", p_peer, p_msg, msg_len);
    err = ZE_W5500_UDPSendTo(&s_eth, sock_idx, p_peer->ipv4, p_peer->port, p_msg, (ze_size_t)msg_len);

    /* TIMEOUT = no ARP reply (laptop gone), LINK = cable out */
    if (ZE_OK != err) {
       ZE_LOGE("      SD UDPSendTo -> 0x%X %s", (unsigned int)err, prv_err_str(err));

        /* Report */
        return SOMEIP_RES_E_TRANSPORT;
    }

    /* Sent */
    return SOMEIP_RES_OK;
}

/** @brief   Random source of the SD delays (hardware RNG)
 *  @param   p_ctx Unused
 *  @return  Random 32 bit value */
static uint32_t prv_sd_rand(INOUT void *p_ctx) {
    (void)p_ctx;

    /* Any value: SD maps it to its range */
    return esp_random();
}

/** @brief   Step 9: start SOME/IP-SD and report the Light service as available
 *  @details Offers start when prv_sd_link_poll() reports the link. The Distance service stays Down until
 *           prv_sd_sensor_poll() reports its sensor. A failure only disables SD. */
static void prv_test_sd(void) {
    someip_sd_cfg_t sd_cfg = {
        .p_services         = s_sd_services,
        .p_states           = s_sd_states,
        .p_subs             = s_sd_subs,
        .p_peers            = s_sd_peers,
        .p_pub              = &s_publisher,
        .p_tx_buf           = s_sd_tx,
        .send               = prv_sd_send,
        .rand               = prv_sd_rand,
        .p_ctx              = NULL,
        .local_sd_endpoint  = {.transport = SOMEIP_TRANSPORT_UDP, .ipv4 = TEST_IPV4, .port = MC_PORT},
        .multicast_endpoint = {.transport = SOMEIP_TRANSPORT_UDP, .ipv4 = {224U, 244U, 224U, 245U}, .port = MC_PORT},
        .timing = {
            .initial_delay_min_ms          = SD_INITIAL_MIN_MS,
            .initial_delay_max_ms          = SD_INITIAL_MAX_MS,
            .repetitions_base_delay_ms     = SD_REPETITION_BASE_MS,
            .cyclic_offer_delay_ms         = SD_CYCLIC_OFFER_MS,
            .request_response_delay_min_ms = SD_RESPONSE_MIN_MS,
            .request_response_delay_max_ms = SD_RESPONSE_MAX_MS,
            .repetitions_max               = SD_REPETITIONS_MAX,
        },
        .tx_buf_size        = SD_TX_SIZE,
        .service_len        = (uint16_t)SD_SERVICE_LEN,
        .sub_len            = (uint16_t)SD_SUB_LEN,
        .peer_len           = (uint16_t)SD_PEER_LEN,
    };
    someip_result_t res = SOMEIP_RES_OK;

    /* SD needs the group (Offer, Find) and unicast (Subscribe, Ack) */
    if ((!s_is_mc_ready) || (!s_is_uc_ready)) {
       ZE_LOGE("[FAIL] 9. SD needs sockets %u and %u", MC_SOCK, UC_SOCK);

        /* SD stays off */
        return;
    }

    res = SOMEIP_SD_Init(&s_sd, &sd_cfg);

    /* Light needs no sensor: available now. Link still reported down here, the service only waits for it */
    if (SOMEIP_RES_OK == res) {
        s_sd_start_ms = (uint32_t)(esp_timer_get_time() / TEST_US_PER_MS);
        res = SOMEIP_SD_SetServiceState(&s_sd, (uint16_t)SD_IDX_LIGHT, true, s_sd_start_ms);
    }

    s_is_sd_ready = (SOMEIP_RES_OK == res);

    /* Result */
    if (s_is_sd_ready) {
        ZE_LOGI("[PASS] 9. SOME/IP-SD ready: Light 0x%04X now, Distance 0x%04X in %u ms", DEMO_SERVICE_ID, DEMO_DIST_SERVICE_ID,
                SD_SENSOR_START_MS);
    } else {
       ZE_LOGE("[FAIL] 9. SOME/IP-SD -> %d %s", res, prv_res_str(res));
    }
}

/** @brief   Give the PHY link state to SD every SD_LINK_POLL_MS
 *  @param   now_ms Current time in milliseconds */
static void prv_sd_link_poll(in uint32_t now_ms) {
    ze_w5500_status_t st;

    /* Not yet time */
    if ((now_ms - s_sd_link_last_ms) < SD_LINK_POLL_MS) {
        /* Nothing to do */
        return;
    }

    s_sd_link_last_ms = now_ms;

    /* Same state twice changes nothing inside SD */
    if (ZE_OK == ZE_W5500_StatusRead(&s_eth, &st)) {
        (void)SOMEIP_SD_SetLinkState(&s_sd, (0U != st.is_link_up), now_ms);
    }
}

/** @brief   Offer the Distance service once its fake sensor has started
 *  @details The Light service is already in its Main Phase then: every service runs its own phases.
 *  @param   now_ms Current time in milliseconds */
static void prv_sd_sensor_poll(in uint32_t now_ms) {
    /* Reported already, or sensor still starting */
    if (s_is_sensor_ready || ((now_ms - s_sd_start_ms) < SD_SENSOR_START_MS)) {
        /* Nothing to do */
        return;
    }

    s_is_sensor_ready = true;
   ZE_LOGI("Distance sensor ready -> offer service 0x%04X", DEMO_DIST_SERVICE_ID);
    (void)SOMEIP_SD_SetServiceState(&s_sd, (uint16_t)SD_IDX_DISTANCE, true, now_ms);
}

/** @brief   Give every SD message waiting in one socket to SOME/IP-SD
 *  @param   sock_idx     MC_SOCK or UC_SOCK
 *  @param   is_multicast true for MC_SOCK: SD answers a multicast Find later, a unicast Find at once
 *  @param   now_ms       Current time in milliseconds */
static void prv_sd_poll(in uint8_t sock_idx, in bool is_multicast, in uint32_t now_ms) {
    someip_endpoint_t peer = {
        .transport = SOMEIP_TRANSPORT_UDP,
        .ipv4      = {0U},
        .port      = 0U,
    };
    someip_message_t msg;
    someip_result_t res = SOMEIP_RES_OK;
    uint32_t pos = 0U;
    ze_size_t len = 0U;
    ze_err_t err = ZE_OK;

    do {
        err = ZE_W5500_UDPRecvFrom(&s_eth, sock_idx, peer.ipv4, &peer.port, s_rx_buf, sizeof(s_rx_buf), &len);

        /* One datagram: the socket it arrived on tells multicast from unicast */
        if ((ZE_OK == err) && (0U != len)) {
           prv_msg_log(is_multicast ? "SD MC <-" : "SD UC <-", &peer, s_rx_buf, (uint32_t)len);
            pos = 0U;
            res = SOMEIP_MessageNext(s_rx_buf, (uint32_t)len, &pos, &msg);

            /* Only SD messages (Message ID 0xFFFF8100) belong to this port */
            if ((SOMEIP_RES_OK == res) && ((uint16_t)SOMEIP_SD_SERVICE_ID == msg.header.service_id) &&
                ((uint16_t)SOMEIP_SD_METHOD_ID == msg.header.method_id)) {
                res = SOMEIP_SD_ProcessMessage(&s_sd, &msg, &peer, is_multicast, now_ms);
            }

            /* Malformed, peer table full, or the answer was not sent */
            if (SOMEIP_RES_OK != res) {
               ZE_LOGW("      SD message -> %d %s", res, prv_res_str(res));
            }
        } else if (ZE_OK != err) {
           ZE_LOGE("[SD sock%u] RX -> 0x%X %s", sock_idx, (unsigned int)err, prv_err_str(err));

            /* RX buffer not consistent: reopen both SD sockets */
            if (ZE_ERR_INVALID_STATE == err) {
               prv_test_mcast();
            }
        }
        /* Stop when empty (len = 0) or on an error */
    } while ((ZE_OK == err) && (0U != len));
}

/** @brief   Test task: steps 1..9 once, then SOME/IP server + events + SD forever
 *  @param   p_arg Unused */
static void prv_test_task(void *p_arg) {
    uint32_t now_ms = 0U;
    ze_err_t err = ZE_OK;

    (void)p_arg;
   ZE_LOGI("===== W5500 + SOME/IP bring-up test =====");

    err = prv_test_open();

    /* Steps 3..4 need a working chip */
    if (ZE_OK == err) {
        (void)prv_test_addr();
        (void)prv_test_link();
       ZE_LOGI("5. Now on the laptop: ping " TEST_IP_FMT " (the W5500 answers by itself)", TEST_IP_ARGS);
        err = prv_test_udp();
    }

    /* SOME/IP needs the socket */
    if ((ZE_OK == err) && (SOMEIP_RES_OK != prv_test_someip())) {
        err = ZE_ERR_INVALID_STATE;
    }

    /* Chip, socket or SOME/IP not usable: stop here, the log says why */
    if (ZE_OK != err) {
       ZE_LOGE    ("===== test stopped =====");
       vTaskDelete(NULL);
    }

    ZE_LOGI("===== SOME/IP Light 0x%04X + Distance 0x%04X on :%u, event 0x%04X every %u ms =====", DEMO_SERVICE_ID,
            DEMO_DIST_SERVICE_ID, TEST_SOMEIP_PORT, DEMO_EVENT_DISTANCE, DEMO_DISTANCE_CYCLE_MS);

   prv_test_mcast();

    /* Service Discovery on the two sockets just opened */
    if (0U != TEST_SD_EN) {
       prv_test_sd();
    }

    for (;;) {
        now_ms = (uint32_t)(esp_timer_get_time() / TEST_US_PER_MS);

        /* 1. Requests from the CCU */
       prv_rx_poll();

        /* 2. Update on change: SetBrightness changed the field value */
        if (s_app.is_brightness_changed) {
            s_app.is_brightness_changed = false;
            (void)SOMEIP_EventNotify(&s_publisher, DEMO_SERVICE_ID, DEMO_EVENT_BRIGHTNESS);
        }

        /* 3. Fake sensor (+10 mm per second), sent by the cyclic update every 2 s */
        s_app.distance_mm = (uint16_t)(DEMO_DISTANCE_BASE_MM +
                                       (DEMO_DISTANCE_STEP_MM * ((now_ms / 1000U) % DEMO_DISTANCE_STEPS)));
        (void)SOMEIP_EventMainFunction(&s_publisher, now_ms);

        /* 4. SOME/IP-SD: link and service state, received Find / Subscribe, then the timers (Offer, TTL) */
        if (s_is_sd_ready) {
           prv_sd_link_poll  (now_ms);
           prv_sd_sensor_poll(now_ms);
           prv_sd_poll       (MC_SOCK, true, now_ms);
           prv_sd_poll       (UC_SOCK, false, now_ms);
            (void)SOMEIP_SD_MainFunction(&s_sd, now_ms);
        }

        /* 5. Multicast text test (step 8), only without SD: its datagrams are not SD messages */
        if (0U == TEST_SD_EN) {
           prv_mc_send(now_ms);

            /* Group socket */
            if (s_is_mc_ready) {
               prv_mc_poll(MC_SOCK, "MC");
            }

            /* Unicast socket */
            if (s_is_uc_ready) {
               prv_mc_poll(UC_SOCK, "UC");
            }
        }

       vTaskDelay(pdMS_TO_TICKS(TEST_LOOP_MS));
    }
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

ze_err_t ZE_W5500_TestStart(void) {
    /* Own task: bigger stack than app_main for the log lines */
    BaseType_t ret = xTaskCreate(prv_test_task, "w5500_test", TEST_TASK_STACK, NULL, TEST_TASK_PRIO, NULL);

    /* Result */
    return (pdPASS == ret) ? ZE_OK : ZE_ERR_NO_MEM;
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/