/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "SOMEIP_SD.h"
#include "SOMEIP_Endian.h"
#include "SOMEIP_Header.h"
#include "SOMEIP_Types.h"

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

static bool prv_is_table_valid(IN void *p_table, IN uint16_t len);
static bool prv_is_timing_cfg_valid(IN someip_sd_timing_cfg_t *p_timing);
static bool prv_is_service_cfg_valid(IN someip_sd_service_cfg_t *p_service, IN someip_publisher_t *p_pub,
                                     IN someip_sd_timing_cfg_t *p_timing);
static uint32_t prv_rand_in_range(INOUT someip_sd_t *p_sd, IN uint32_t min_ms, IN uint32_t max_ms);
static void prv_enter_initial_wait(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN uint32_t now_ms);
static void prv_remove_subscription(INOUT someip_sd_t *p_sd, INOUT someip_sd_subscription_t *p_sub);
static someip_result_t prv_send_entry(INOUT someip_sd_t *p_sd, IN someip_sd_entry_t *p_entry, IN someip_endpoint_t *p_option,
                                      IN someip_endpoint_t *p_dst, INOUT someip_sd_tx_session_t *p_session);
static someip_result_t prv_send_offer(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN uint32_t ttl_s,
                                      IN someip_endpoint_t *p_dst, INOUT someip_sd_tx_session_t *p_session);
static someip_result_t prv_send_subscribe_ack(INOUT someip_sd_t *p_sd, IN someip_sd_entry_t *p_subscribe, IN uint32_t ttl_s,
                                              INOUT someip_sd_peer_t *p_peer);
static bool prv_is_due(IN uint32_t now_ms, IN uint32_t due_ms);
static void prv_enter_main(INOUT someip_sd_service_state_t *p_state, IN uint32_t cyclic_ms, IN uint32_t now_ms);
static someip_result_t prv_run_phase(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN uint32_t now_ms);
static someip_result_t prv_run_answer(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN uint32_t now_ms);
static bool prv_is_same_endpoint(IN someip_endpoint_t *p_a, IN someip_endpoint_t *p_b);
static someip_sd_peer_t *prv_get_peer(INOUT someip_sd_t *p_sd, IN someip_sd_message_t *p_msg, IN someip_endpoint_t *p_src);
static void prv_remove_peer_subscriptions(INOUT someip_sd_t *p_sd, IN someip_sd_peer_t *p_peer);
static bool prv_is_find_match(IN someip_sd_service_cfg_t *p_service, IN someip_sd_entry_t *p_entry);
static bool prv_find_eventgroup(IN someip_sd_t *p_sd, IN someip_sd_entry_t *p_entry, OUT uint16_t *p_service_idx,
                                OUT uint16_t *p_eventgroup_idx);
static someip_result_t prv_get_udp_endpoint(IN someip_sd_message_t *p_msg, IN someip_sd_entry_t *p_entry,
                                            OUT someip_endpoint_t *p_endpoint);
static someip_sd_subscription_t *prv_find_subscription(INOUT someip_sd_t *p_sd, IN uint16_t service_idx,
                                                       IN uint16_t eventgroup_idx, IN someip_endpoint_t *p_client);
static someip_sd_subscription_t *prv_get_free_subscription(INOUT someip_sd_t *p_sd);
static void prv_set_expiry(INOUT someip_sd_subscription_t *p_sub, IN someip_sd_entry_t *p_entry, IN uint32_t now_ms);
static bool prv_add_events(INOUT someip_sd_t *p_sd, IN someip_sd_subscription_t *p_sub);
static someip_result_t prv_handle_find(INOUT someip_sd_t *p_sd, IN someip_sd_entry_t *p_entry, INOUT someip_sd_peer_t *p_peer,
                                       IN bool is_multicast, IN uint32_t now_ms);
static someip_result_t prv_handle_subscribe(INOUT someip_sd_t *p_sd, IN someip_sd_message_t *p_msg, IN someip_sd_entry_t *p_entry,
                                            INOUT someip_sd_peer_t *p_peer, IN uint32_t now_ms);
static void prv_handle_stop_subscribe(INOUT someip_sd_t *p_sd, IN someip_sd_message_t *p_msg, IN someip_sd_entry_t *p_entry);

static bool prv_is_table_valid(IN void *p_table, IN uint16_t len) {
    /* A table may be NULL only when it has no entries */
    return (bool)((NULL != p_table) || (0U == len));
}

static bool prv_is_timing_cfg_valid(IN someip_sd_timing_cfg_t *p_timing) {
    uint32_t last_shift;

    /* INITIAL_DELAY range must not be reversed (Table 6.1) */
    if (p_timing->initial_delay_min_ms > p_timing->initial_delay_max_ms) {
        /* Reversed range */
        return false;
    }

    /* REQUEST_RESPONSE_DELAY range must not be reversed (Table 6.1) */
    if (p_timing->request_response_delay_min_ms > p_timing->request_response_delay_max_ms) {
        /* Reversed range */
        return false;
    }

    /* REPETITIONS_MAX = 0 skips the Repetition Phase [PRS_SOMEIPSD_00409]: no repetition delay to compute */
    if (0U == p_timing->repetitions_max) {
        /* Timing valid */
        return true;
    }

    /* The shift of the last timer must stay below 32 bit [PRS_SOMEIPSD_00406] */
    if ((uint32_t)p_timing->repetitions_max > SOMEIP_SD_REPETITIONS_MAX_LIMIT) {
        /* Too many repetitions */
        return false;
    }

    /* Last timer (1U << last_shift) * base must fit in uint32_t: same as base <= UINT32_MAX >> last_shift.
     * The last timer is set with run = REPETITIONS_MAX - 1: the last repetition goes straight to the Main Phase,
     * as in example [PRS_SOMEIPSD_00416] */
    last_shift = (uint32_t)p_timing->repetitions_max - 1U;

    /* Timing valid when the last repetition delay does not overflow */
    return p_timing->repetitions_base_delay_ms <= (UINT32_MAX >> last_shift);
}

static bool prv_is_service_cfg_valid(IN someip_sd_service_cfg_t *p_service, IN someip_publisher_t *p_pub,
                                     IN someip_sd_timing_cfg_t *p_timing) {
    someip_sd_eventgroup_cfg_t const *p_eg      = NULL;
    uint16_t                          eg        = 0U;
    uint32_t                          cyclic_ms = p_timing->cyclic_offer_delay_ms;
    uint32_t                          rep_gap_ms;

    /* Service ID 0x0000 reserved, 0xFFFE non-SOME/IP, 0xFFFF SOME/IP and SD itself [PRS_SOMEIPSD_00515] */
    if (((someip_service_id_t)SOMEIP_SD_ID_RESERVED == p_service->service_id) ||
        ((someip_service_id_t)SOMEIP_SD_SERVICE_ID_NON_SOMEIP == p_service->service_id) ||
        ((someip_service_id_t)SOMEIP_SD_SERVICE_ID_SD == p_service->service_id)) {
        /* Reserved Service ID */
        return false;
    }

    /* Instance ID 0x0000 is reserved, 0xFFFF means "all instances" [PRS_SOMEIPSD_00516] */
    if (((uint16_t)SOMEIP_SD_ID_RESERVED == p_service->instance_id) ||
        ((uint16_t)SOMEIP_SD_INSTANCE_ID_ALL == p_service->instance_id)) {
        /* Reserved Instance ID */
        return false;
    }

    /* Major Version 0xFF means "any version", only for Find [PRS_SOMEIPSD_00351] */
    if ((uint8_t)SOMEIP_SD_MAJOR_VERSION_ANY == p_service->major_version) {
        /* Not a real version */
        return false;
    }

    /* Minor Version 0xFFFFFFFF means "any version", only for Find [PRS_SOMEIPSD_00351] */
    if (SOMEIP_SD_MINOR_VERSION_ANY == p_service->minor_version) {
        /* Not a real version */
        return false;
    }

    /* Offer TTL 0 would be a StopOffer [PRS_SOMEIPSD_00356]; TTL is a 24 bit field [PRS_SOMEIPSD_00268] */
    if ((0U == p_service->offer_ttl_s) || (p_service->offer_ttl_s > SOMEIP_SD_TTL_MASK)) {
        /* TTL out of range */
        return false;
    }

    /* Cyclic offer must come before the TTL runs out, else clients see the service vanish (design choice).
     * Integer division instead of ttl * 1000: no overflow. TTL 0xFFFFFF never runs out, cyclic 0 = no cyclic offer */
    if ((SOMEIP_SD_TTL_INFINITE != p_service->offer_ttl_s) && (0U != cyclic_ms) &&
        ((cyclic_ms / SOMEIP_SD_MS_PER_S) >= p_service->offer_ttl_s)) {
        /* Cyclic offer too slow for this TTL */
        return false;
    }

    /* Same for the longest gap of the Repetition Phase, (2^(REPETITIONS_MAX - 1)) * BASE [PRS_SOMEIPSD_00406] (design choice).
     * No overflow: checked by prv_is_timing_cfg_valid */
    if ((SOMEIP_SD_TTL_INFINITE != p_service->offer_ttl_s) && (0U != p_timing->repetitions_max)) {
        rep_gap_ms = p_timing->repetitions_base_delay_ms << ((uint32_t)p_timing->repetitions_max - 1U);

        /* Repetition gap too long for this TTL */
        if ((rep_gap_ms / SOMEIP_SD_MS_PER_S) >= p_service->offer_ttl_s) {
            /* Repetition too slow for this TTL */
            return false;
        }
    }

    /* Endpoint of the service: UDP only on the ZECU, port 0 is not a valid port */
    if ((SOMEIP_TRANSPORT_UDP != p_service->endpoint.transport) || (0U == p_service->endpoint.port)) {
        /* Invalid endpoint */
        return false;
    }

    /* Eventgroup table must exist when eventgroup_len > 0 */
    if (!prv_is_table_valid(p_service->p_eventgroups, p_service->eventgroup_len)) {
        /* Table missing */
        return false;
    }

    /* Events of the eventgroups are sent by the publisher */
    if ((0U != p_service->eventgroup_len) && (NULL == p_pub)) {
        /* No publisher */
        return false;
    }

    /* Check every eventgroup of the service */
    for (eg = 0U; eg < p_service->eventgroup_len; eg++) {
        p_eg = &p_service->p_eventgroups[eg];

        /* Eventgroup ID 0x0000 is reserved, 0xFFFF means "all eventgroups" [PRS_SOMEIPSD_00531] */
        if (((someip_eventgroup_id_t)SOMEIP_SD_ID_RESERVED == p_eg->eventgroup_id) ||
            ((someip_eventgroup_id_t)SOMEIP_SD_EVENTGROUP_ID_ALL == p_eg->eventgroup_id)) {
            /* Reserved Eventgroup ID */
            return false;
        }

        /* Event table must exist when event_len > 0 */
        if (!prv_is_table_valid(p_eg->p_event_ids, p_eg->event_len)) {
            /* Table missing */
            return false;
        }
    }

    /* Service valid */
    return true;
}

static uint32_t prv_rand_in_range(INOUT someip_sd_t *p_sd, IN uint32_t min_ms, IN uint32_t max_ms) {
    uint32_t span  = (max_ms - min_ms) + 1U;
    uint32_t value = p_sd->cfg.rand(p_sd->cfg.p_ctx);

    /* min = 0 and max = UINT32_MAX: span wrapped to 0, every random value is in range */
    if (0U == span) {
        /* Whole 32 bit range */
        return value;
    }

    /* Random value between min and max, both included [PRS_SOMEIPSD_00401] [00421] */
    return min_ms + (value % span);
}

static void prv_enter_initial_wait(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN uint32_t now_ms) {
    someip_sd_service_state_t *p_state = &p_sd->cfg.p_states[service_idx];
    someip_sd_timing_cfg_t    *p_timing = &p_sd->cfg.timing;

    /* Own random delay per service [PRS_SOMEIPSD_00399] [00401] [00805]; wrap of timer_ms is fine (compared by difference) */
    p_state->phase    = SOMEIP_SD_PHASE_INITIAL_WAIT;
    p_state->run      = 0U;
    p_state->timer_ms = now_ms + prv_rand_in_range(p_sd, p_timing->initial_delay_min_ms, p_timing->initial_delay_max_ms);

    /* A Find answered before the restart is not owed any more: Find in Initial Wait is ignored [PRS_SOMEIPSD_00839] */
    p_state->is_answer_pending = 0U;
}

static void prv_remove_subscription(INOUT someip_sd_t *p_sd, INOUT someip_sd_subscription_t *p_sub) {
    someip_sd_service_cfg_t const    *p_service = &p_sd->cfg.p_services[p_sub->service_idx];
    someip_sd_eventgroup_cfg_t const *p_eg      = &p_service->p_eventgroups[p_sub->eventgroup_idx];
    uint16_t                          ev        = 0U;

    /* Stop every event of the eventgroup for this client. p_pub is not NULL: Init checks it for eventgroups */
    for (ev = 0U; ev < p_eg->event_len; ev++) {
        /* E_NOT_FOUND (already removed, e.g. event shared with another eventgroup) leaves nothing to undo */
        (void)SOMEIP_EventUnsubscribe(p_sd->cfg.p_pub, p_service->service_id, p_eg->p_event_ids[ev], &p_sub->client_endpoint);
    }

    /* Free the entry */
    (void)memset(p_sub, 0, sizeof(someip_sd_subscription_t));
}

static someip_result_t prv_send_entry(INOUT someip_sd_t *p_sd, IN someip_sd_entry_t *p_entry, IN someip_endpoint_t *p_option,
                                      IN someip_endpoint_t *p_dst, INOUT someip_sd_tx_session_t *p_session) {
    uint8_t        *p_payload   = &p_sd->cfg.p_tx_buf[SOMEIP_HEADER_SIZE];
    uint32_t        ofs_options = (uint32_t)SOMEIP_SD_OFS_ENTRIES + (uint32_t)SOMEIP_SD_ENTRY_SIZE;
    uint32_t        options_len = (NULL == p_option) ? 0U : (uint32_t)SOMEIP_SD_OPT_IPV4_SIZE;
    uint32_t        payload_len = (uint32_t)SOMEIP_SD_PAYLOAD_MIN + (uint32_t)SOMEIP_SD_ENTRY_SIZE + options_len;
    someip_header_t hdr;
    uint8_t         flags = 0U;
    someip_result_t res   = SOMEIP_RES_OK;

    /* Entries array: one entry */
    SOMEIP_WriteU32Be(&p_payload[SOMEIP_SD_OFS_ENTRIES_LENGTH], (uint32_t)SOMEIP_SD_ENTRY_SIZE);
    res = SOMEIP_SD_EncodeEntry(p_entry, &p_payload[SOMEIP_SD_OFS_ENTRIES]);
    if (SOMEIP_RES_OK != res) {
        /* Entry not encoded */
        return res;
    }

    /* Options array: empty, or one IPv4 Endpoint option */
    SOMEIP_WriteU32Be(&p_payload[ofs_options], options_len);
    if (NULL != p_option) {
        res = SOMEIP_SD_EncodeIpv4Option((uint8_t)SOMEIP_SD_OPT_IPV4_ENDPOINT, p_option,
                                         &p_payload[ofs_options + (uint32_t)SOMEIP_SD_ARRAY_LENGTH_SIZE]);
        if (SOMEIP_RES_OK != res) {
            /* Option not encoded */
            return res;
        }
    }

    /* Session ID is taken last, when nothing else can fail before the send: one per message sent [PRS_SOMEIPSD_00157] */
    (void)memset(&hdr, 0, sizeof(hdr));
    hdr.session_id                         = SOMEIP_SD_TxSessionNext(p_session, &flags);
    p_payload[SOMEIP_SD_OFS_FLAGS]         = flags;
    (void)memset(&p_payload[SOMEIP_SD_OFS_RESERVED], 0, (size_t)SOMEIP_SD_FLAGS_RESERVED_SIZE - 1U);

    /* SOME/IP header of every SD message [PRS_SOMEIPSD_00251] */
    hdr.service_id        = (someip_service_id_t)SOMEIP_SD_SERVICE_ID;
    hdr.method_id         = (someip_method_id_t)SOMEIP_SD_METHOD_ID;
    hdr.length            = (someip_length_t)SOMEIP_HEADER_PART2_SIZE + payload_len;
    hdr.client_id         = (someip_client_id_t)SOMEIP_SD_CLIENT_ID;
    hdr.protocol_version  = (someip_protocol_version_t)SOMEIP_PROTOCOL_VERSION;
    hdr.interface_version = (someip_interface_version_t)SOMEIP_SD_INTERFACE_VERSION;
    hdr.message_type      = (someip_message_type_t)SOMEIP_MT_NOTIFICATION;
    hdr.return_code       = (someip_return_code_t)SOMEIP_E_OK;
    res                   = SOMEIP_HeaderEncode(&hdr, p_sd->cfg.p_tx_buf, p_sd->cfg.tx_buf_size);
    if (SOMEIP_RES_OK != res) {
        /* Header not encoded */
        return res;
    }

    /* Send header + payload; tx_buf_size >= SOMEIP_SD_OFFER_MSG_SIZE (the largest message) is checked by Init */
    return p_sd->cfg.send(p_dst, p_sd->cfg.p_tx_buf, (uint32_t)SOMEIP_HEADER_SIZE + payload_len, p_sd->cfg.p_ctx);
}

static someip_result_t prv_send_offer(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN uint32_t ttl_s,
                                      IN someip_endpoint_t *p_dst, INOUT someip_sd_tx_session_t *p_session) {
    someip_sd_service_cfg_t const *p_service = &p_sd->cfg.p_services[service_idx];
    someip_sd_entry_t              entry;

    /* Offer entry, fields as in [PRS_SOMEIPSD_00356]; TTL 0 makes it a StopOffer, all else the same [00364].
     * Run 1 = option 0, the IPv4 Endpoint of the service [00357]; a StopOffer references the same option [00840] */
    (void)memset(&entry, 0, sizeof(entry));
    entry.type          = (uint8_t)SOMEIP_SD_ENTRY_OFFER_SERVICE;
    entry.index1        = 0U;
    entry.num_opt1      = 1U;
    entry.service_id    = p_service->service_id;
    entry.instance_id   = p_service->instance_id;
    entry.major_version = p_service->major_version;
    entry.ttl_s         = ttl_s;
    entry.minor_version = p_service->minor_version;

    /* One message: Offer entry + IPv4 Endpoint option */
    return prv_send_entry(p_sd, &entry, &p_service->endpoint, p_dst, p_session);
}

static someip_result_t prv_send_subscribe_ack(INOUT someip_sd_t *p_sd, IN someip_sd_entry_t *p_subscribe, IN uint32_t ttl_s,
                                              INOUT someip_sd_peer_t *p_peer) {
    someip_sd_entry_t entry;

    /* Ack: Service, Instance, Major, Eventgroup, TTL and Counter as in the Subscribe [PRS_SOMEIPSD_00391].
     * Nack: the same with TTL 0 [00394]. No option: events are not sent by multicast [00392] */
    (void)memset(&entry, 0, sizeof(entry));
    entry.type          = (uint8_t)SOMEIP_SD_ENTRY_SUBSCRIBE_ACK;
    entry.service_id    = p_subscribe->service_id;
    entry.instance_id   = p_subscribe->instance_id;
    entry.major_version = p_subscribe->major_version;
    entry.eventgroup_id = p_subscribe->eventgroup_id;
    entry.counter       = p_subscribe->counter;
    entry.ttl_s         = ttl_s;

    /* Unicast to the SD endpoint of the client, on its own session counter [PRS_SOMEIPSD_00160] */
    return prv_send_entry(p_sd, &entry, NULL, &p_peer->sd_endpoint, &p_peer->tx_unicast);
}

static bool prv_is_due(IN uint32_t now_ms, IN uint32_t due_ms) {
    /* Difference read as signed: right across the wrap of now_ms, as long as due_ms is less than 2^31 ms away */
    return (int32_t)(now_ms - due_ms) >= 0;
}

static void prv_enter_main(INOUT someip_sd_service_state_t *p_state, IN uint32_t cyclic_ms, IN uint32_t now_ms) {
    /* First Offer of the Main Phase after 1 * CYCLIC_OFFER_DELAY [PRS_SOMEIPSD_00411] (text kept over Figure 5.16,
     * which sends at once) */
    p_state->phase    = SOMEIP_SD_PHASE_MAIN;
    p_state->timer_ms = now_ms + cyclic_ms;
}

static someip_result_t prv_run_phase(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN uint32_t now_ms) {
    someip_sd_service_state_t    *p_state      = &p_sd->cfg.p_states[service_idx];
    someip_sd_timing_cfg_t const *p_timing     = &p_sd->cfg.timing;
    bool                          is_offer_due = false;

    /* Timer of the phase expired (Figure 5.16). State changes first, so a failed send does not repeat every call */
    switch (p_state->phase) {
    case SOMEIP_SD_PHASE_INITIAL_WAIT:
        /* First Offer [PRS_SOMEIPSD_00404] */
        is_offer_due = true;

        /* REPETITIONS_MAX = 0: straight to the Main Phase [PRS_SOMEIPSD_00409] */
        if (0U == p_timing->repetitions_max) {
            prv_enter_main(p_state, p_timing->cyclic_offer_delay_ms, now_ms);
        } else {
            /* Repetition Phase: run = 0, timer (2^0) * BASE [PRS_SOMEIPSD_00405] */
            p_state->phase    = SOMEIP_SD_PHASE_REPETITION;
            p_state->run      = 0U;
            p_state->timer_ms = now_ms + p_timing->repetitions_base_delay_ms;
        }
        break;

    case SOMEIP_SD_PHASE_REPETITION:
        /* REPETITIONS_MAX Offers, the delay doubles after each [PRS_SOMEIPSD_00406] [00407] */
        is_offer_due = true;
        p_state->run++;

        /* Last repetition sent: Main Phase at once, no extra (2^REPETITIONS_MAX) * BASE wait, as in example
         * [PRS_SOMEIPSD_00416]. Text [00411] then waits CYCLIC_OFFER_DELAY: Figure 5.16 would add both gaps */
        if (p_state->run >= p_timing->repetitions_max) {
            /* Enter the Main Phase [PRS_SOMEIPSD_00410] */
            prv_enter_main(p_state, p_timing->cyclic_offer_delay_ms, now_ms);
        } else {
            /* Next repetition after (2^run) * BASE. No overflow: run < REPETITIONS_MAX, checked by Init */
            p_state->timer_ms = now_ms + (p_timing->repetitions_base_delay_ms << (uint32_t)p_state->run);
        }
        break;

    case SOMEIP_SD_PHASE_MAIN:
        /* Cyclic Offer only when CYCLIC_OFFER_DELAY is configured [PRS_SOMEIPSD_00412] [00413] */
        if (0U != p_timing->cyclic_offer_delay_ms) {
            is_offer_due = true;
            p_state->timer_ms = now_ms + p_timing->cyclic_offer_delay_ms;
        }
        break;

    default:
        /* Down Phase: no timer */
        break;
    }

    /* Nothing to send in this step */
    if (!is_offer_due) {
        /* Phase handled */
        return SOMEIP_RES_OK;
    }

    /* Offer by multicast to every client */
    return prv_send_offer(p_sd, service_idx, p_sd->cfg.p_services[service_idx].offer_ttl_s, &p_sd->cfg.multicast_endpoint,
                          &p_sd->tx_multicast);
}

static someip_result_t prv_run_answer(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN uint32_t now_ms) {
    someip_sd_service_state_t *p_state   = &p_sd->cfg.p_states[service_idx];
    uint32_t                   cyclic_ms = p_sd->cfg.timing.cyclic_offer_delay_ms;

    /* The answer is due: owed no more, whatever happens below */
    p_state->is_answer_pending = 0U;

    /* Service went down (or restarted) since the Find: nothing to answer */
    if ((SOMEIP_SD_PHASE_REPETITION != p_state->phase) && (SOMEIP_SD_PHASE_MAIN != p_state->phase)) {
        /* No answer */
        return SOMEIP_RES_OK;
    }

    /* Main Phase: the answer counts as the cyclic Offer, the timer restarts (Figure 5.16, receive(FindService)
     * resetTimer). Repetition Phase: timer kept, so the doubling of [PRS_SOMEIPSD_00406] is not disturbed (design) */
    if ((SOMEIP_SD_PHASE_MAIN == p_state->phase) && (0U != cyclic_ms)) {
        p_state->timer_ms = now_ms + cyclic_ms;
    }

    /* Multicast Offer after a multicast Find [PRS_SOMEIPSD_00417]: one answer for every client that asked */
    return prv_send_offer(p_sd, service_idx, p_sd->cfg.p_services[service_idx].offer_ttl_s, &p_sd->cfg.multicast_endpoint,
                          &p_sd->tx_multicast);
}

static bool prv_is_same_endpoint(IN someip_endpoint_t *p_a, IN someip_endpoint_t *p_b) {
    /* Same transport, address and port */
    return (bool)((p_a->transport == p_b->transport) && (p_a->port == p_b->port) &&
                  (0 == memcmp(p_a->ipv4, p_b->ipv4, (size_t)SOMEIP_IPV4_ADDR_SIZE)));
}

static someip_sd_peer_t *prv_get_peer(INOUT someip_sd_t *p_sd, IN someip_sd_message_t *p_msg, IN someip_endpoint_t *p_src) {
    someip_sd_peer_t  *p_peer = NULL;
    someip_sd_peer_t  *p_free = NULL;
    someip_sd_option_t option;
    someip_endpoint_t  sd_endpoint = *p_src;
    uint16_t           idx         = 0U;

    /* SD Endpoint option is always the first option, if present [PRS_SOMEIPSD_00651]; it replaces the source [00549] */
    if ((SOMEIP_RES_OK == SOMEIP_SD_DecodeOption(p_msg, 0U, &option)) &&
        ((uint8_t)SOMEIP_SD_OPT_IPV4_SD_ENDPOINT == option.type)) {
        sd_endpoint = option.endpoint;
    }

    /* Known peer, or the first free entry */
    for (idx = 0U; idx < p_sd->cfg.peer_len; idx++) {
        p_peer = &p_sd->cfg.p_peers[idx];

        /* Used entry: same SD endpoint? */
        if (0U != p_peer->used) {
            /* Known peer */
            if (prv_is_same_endpoint(&p_peer->sd_endpoint, &sd_endpoint)) {
                /* Found */
                return p_peer;
            }
        }
        /* Free entry: keep the first one */
        else if (NULL == p_free) {
            p_free = p_peer;
        }
        /* Other free entry */
        else {
            /* Nothing to do */
        }
    }

    /* Table full */
    if (NULL == p_free) {
        /* No peer */
        return NULL;
    }

    /* New peer: sessions cleared, tx_unicast starts at 1 with Reboot 1 (SOMEIP_SD_TxSessionNext()) */
    (void)memset(p_free, 0, sizeof(someip_sd_peer_t));
    p_free->sd_endpoint = sd_endpoint;
    p_free->used        = 1U;

    /* New peer */
    return p_free;
}

static void prv_remove_peer_subscriptions(INOUT someip_sd_t *p_sd, IN someip_sd_peer_t *p_peer) {
    someip_sd_subscription_t *p_sub = NULL;
    uint16_t                  idx   = 0U;

    /* The client endpoint of a subscription is not the SD endpoint (other port): the client is known by its IP */
    for (idx = 0U; idx < p_sd->cfg.sub_len; idx++) {
        p_sub = &p_sd->cfg.p_subs[idx];

        /* Used entry of this client */
        if ((0U != p_sub->used) &&
            (0 == memcmp(p_sub->client_endpoint.ipv4, p_peer->sd_endpoint.ipv4, (size_t)SOMEIP_IPV4_ADDR_SIZE))) {
            prv_remove_subscription(p_sd, p_sub);
        }
    }
}

static bool prv_is_find_match(IN someip_sd_service_cfg_t *p_service, IN someip_sd_entry_t *p_entry) {
    /* Exact values, or the "any" value of each field [PRS_SOMEIPSD_00825] */
    bool is_service  = (bool)(((someip_service_id_t)SOMEIP_SD_SERVICE_ID_ANY == p_entry->service_id) ||
                              (p_service->service_id == p_entry->service_id));
    bool is_instance = (bool)(((uint16_t)SOMEIP_SD_INSTANCE_ID_ALL == p_entry->instance_id) ||
                              (p_service->instance_id == p_entry->instance_id));
    bool is_major    = (bool)(((uint8_t)SOMEIP_SD_MAJOR_VERSION_ANY == p_entry->major_version) ||
                              (p_service->major_version == p_entry->major_version));
    bool is_minor    = (bool)((SOMEIP_SD_MINOR_VERSION_ANY == p_entry->minor_version) ||
                              (p_service->minor_version == p_entry->minor_version));

    /* All four fields must match */
    return (bool)(is_service && is_instance && is_major && is_minor);
}

static bool prv_find_eventgroup(IN someip_sd_t *p_sd, IN someip_sd_entry_t *p_entry, OUT uint16_t *p_service_idx,
                                OUT uint16_t *p_eventgroup_idx) {
    someip_sd_service_cfg_t const *p_service = NULL;
    uint16_t                       svc       = 0U;
    uint16_t                       eg        = 0U;

    /* Service ID, Instance ID, Major Version and Eventgroup ID match exactly, no "any" value [PRS_SOMEIPSD_00828] */
    for (svc = 0U; svc < p_sd->cfg.service_len; svc++) {
        p_service = &p_sd->cfg.p_services[svc];

        /* Other service instance */
        if ((p_service->service_id != p_entry->service_id) || (p_service->instance_id != p_entry->instance_id) ||
            (p_service->major_version != p_entry->major_version)) {
            continue;
        }

        /* Eventgroup of this service instance */
        for (eg = 0U; eg < p_service->eventgroup_len; eg++) {
            /* Found */
            if (p_service->p_eventgroups[eg].eventgroup_id == p_entry->eventgroup_id) {
                *p_service_idx    = svc;
                *p_eventgroup_idx = eg;

                /* Eventgroup known */
                return true;
            }
        }
    }

    /* Unknown */
    return false;
}

static someip_result_t prv_get_udp_endpoint(IN someip_sd_message_t *p_msg, IN someip_sd_entry_t *p_entry,
                                            OUT someip_endpoint_t *p_endpoint) {
    someip_sd_option_t option;
    uint16_t           first[2] = {p_entry->index1, p_entry->index2};
    uint16_t           count[2] = {p_entry->num_opt1, p_entry->num_opt2};
    uint16_t           run      = 0U;
    uint16_t           num      = 0U;
    uint16_t           opt_idx  = 0U;
    bool               is_found = false;

    /* Every option of run 1 and run 2 [PRS_SOMEIPSD_00268] */
    for (run = 0U; run < 2U; run++) {
        for (num = 0U; num < count[run]; num++) {
            opt_idx = first[run] + num;

            /* Referenced option must exist [PRS_SOMEIPSD_00130]; an index past 255 cannot exist */
            if ((opt_idx > (uint16_t)UINT8_MAX) || (SOMEIP_RES_OK != SOMEIP_SD_DecodeOption(p_msg, (uint8_t)opt_idx, &option))) {
                /* Missing or broken option */
                return SOMEIP_RES_E_MALFORMED;
            }

            /* UDP Endpoint: where the events go [PRS_SOMEIPSD_00484] */
            if (((uint8_t)SOMEIP_SD_OPT_IPV4_ENDPOINT == option.type) && (SOMEIP_TRANSPORT_UDP == option.endpoint.transport)) {
                /* A second, different UDP endpoint is a conflict [PRS_SOMEIPSD_00130]; the same one is redundant [00231] */
                if (is_found && !prv_is_same_endpoint(p_endpoint, &option.endpoint)) {
                    /* Conflict */
                    return SOMEIP_RES_E_MALFORMED;
                }

                *p_endpoint = option.endpoint;
                is_found    = true;
            }
            /* Not supported and not discardable [PRS_SOMEIPSD_00130]. A TCP endpoint is not needed by a UDP only
             * eventgroup and is ignored, like a discardable option [00231] */
            else if (((uint8_t)SOMEIP_SD_OPT_IPV4_ENDPOINT != option.type) && (0U == option.is_discardable)) {
                /* Unsupported option */
                return SOMEIP_RES_E_MALFORMED;
            }
            /* Ignored option */
            else {
                /* Nothing to do */
            }
        }
    }

    /* A UDP endpoint is required [PRS_SOMEIPSD_00810] */
    return is_found ? SOMEIP_RES_OK : SOMEIP_RES_E_NOT_FOUND;
}

static someip_sd_subscription_t *prv_find_subscription(INOUT someip_sd_t *p_sd, IN uint16_t service_idx,
                                                       IN uint16_t eventgroup_idx, IN someip_endpoint_t *p_client) {
    someip_sd_subscription_t *p_sub = NULL;
    uint16_t                  idx   = 0U;

    /* Same eventgroup of the same service, same client endpoint */
    for (idx = 0U; idx < p_sd->cfg.sub_len; idx++) {
        p_sub = &p_sd->cfg.p_subs[idx];

        /* Found */
        if ((0U != p_sub->used) && (service_idx == p_sub->service_idx) && (eventgroup_idx == p_sub->eventgroup_idx) &&
            prv_is_same_endpoint(&p_sub->client_endpoint, p_client)) {
            /* Existing subscription */
            return p_sub;
        }
    }

    /* Not subscribed */
    return NULL;
}

static someip_sd_subscription_t *prv_get_free_subscription(INOUT someip_sd_t *p_sd) {
    uint16_t idx = 0U;

    /* First free entry */
    for (idx = 0U; idx < p_sd->cfg.sub_len; idx++) {
        /* Free */
        if (0U == p_sd->cfg.p_subs[idx].used) {
            /* Found */
            return &p_sd->cfg.p_subs[idx];
        }
    }

    /* Table full */
    return NULL;
}

static void prv_set_expiry(INOUT someip_sd_subscription_t *p_sub, IN someip_sd_entry_t *p_entry, IN uint32_t now_ms) {
    /* Counter of the Subscribe, echoed in the Ack [PRS_SOMEIPSD_00391] */
    p_sub->counter = p_entry->counter;

    /* 0xFFFFFF never runs out; a TTL too long for the wrap-safe compare is kept as infinite too (design) */
    if (p_entry->ttl_s > SOMEIP_SD_TTL_MAX_TIMED_S) {
        p_sub->is_infinite = 1U;
        p_sub->expire_ms   = 0U;
    } else {
        /* TTL in seconds, timers in ms: no overflow, ttl_s <= SOMEIP_SD_TTL_MAX_TIMED_S */
        p_sub->is_infinite = 0U;
        p_sub->expire_ms   = now_ms + (p_entry->ttl_s * SOMEIP_SD_MS_PER_S);
    }
}

static bool prv_add_events(INOUT someip_sd_t *p_sd, IN someip_sd_subscription_t *p_sub) {
    someip_sd_service_cfg_t const    *p_service = &p_sd->cfg.p_services[p_sub->service_idx];
    someip_sd_eventgroup_cfg_t const *p_eg      = &p_service->p_eventgroups[p_sub->eventgroup_idx];
    someip_result_t                   res       = SOMEIP_RES_OK;
    uint16_t                          ev        = 0U;

    /* Every event of the eventgroup goes to the client; a field sends its value at once (initial event) */
    for (ev = 0U; ev < p_eg->event_len; ev++) {
        res = SOMEIP_EventSubscribe(p_sd->cfg.p_pub, p_service->service_id, p_eg->p_event_ids[ev], &p_sub->client_endpoint);

        /* Not subscribed (event unknown to the publisher, or its table full); other errors only lost the initial event */
        if ((SOMEIP_RES_E_PARAM == res) || (SOMEIP_RES_E_NOT_FOUND == res) || (SOMEIP_RES_E_NO_SPACE == res)) {
            /* Failed */
            return false;
        }
    }

    /* Every event subscribed */
    return true;
}

static someip_result_t prv_handle_find(INOUT someip_sd_t *p_sd, IN someip_sd_entry_t *p_entry, INOUT someip_sd_peer_t *p_peer,
                                       IN bool is_multicast, IN uint32_t now_ms) {
    someip_sd_service_state_t    *p_state  = NULL;
    someip_sd_timing_cfg_t const *p_timing = &p_sd->cfg.timing;
    someip_result_t               res      = SOMEIP_RES_OK;
    someip_result_t               last_err = SOMEIP_RES_OK;
    uint16_t                      idx      = 0U;

    /* With "any" values one Find can match several services: check each */
    for (idx = 0U; idx < p_sd->cfg.service_len; idx++) {
        p_state = &p_sd->cfg.p_states[idx];

        /* Only matching services that are offered: Down has nothing, Initial Wait ignores Find [PRS_SOMEIPSD_00839] */
        if (!prv_is_find_match(&p_sd->cfg.p_services[idx], p_entry) ||
            ((SOMEIP_SD_PHASE_REPETITION != p_state->phase) && (SOMEIP_SD_PHASE_MAIN != p_state->phase))) {
            continue;
        }

        /* By multicast: answer later by multicast [PRS_SOMEIPSD_00417] [00421]; an answer already owed keeps its time */
        if (is_multicast) {
            /* First Find since the last answer */
            if (0U == p_state->is_answer_pending) {
                p_state->is_answer_pending = 1U;
                p_state->answer_due_ms     = now_ms + prv_rand_in_range(p_sd, p_timing->request_response_delay_min_ms,
                                                                        p_timing->request_response_delay_max_ms);
            }
        } else {
            /* By unicast: unicast Offer at once [PRS_SOMEIPSD_00419] [00422] */
            res = prv_send_offer(p_sd, idx, p_sd->cfg.p_services[idx].offer_ttl_s, &p_peer->sd_endpoint, &p_peer->tx_unicast);

            /* Remember the error, go on with the next service */
            if (SOMEIP_RES_OK != res) {
                last_err = res;
            }
        }
    }

    /* OK or the last send error */
    return last_err;
}

static someip_result_t prv_handle_subscribe(INOUT someip_sd_t *p_sd, IN someip_sd_message_t *p_msg, IN someip_sd_entry_t *p_entry,
                                            INOUT someip_sd_peer_t *p_peer, IN uint32_t now_ms) {
    someip_sd_subscription_t *p_sub          = NULL;
    someip_sd_phase_t         phase          = SOMEIP_SD_PHASE_DOWN;
    someip_endpoint_t         client         = {0};
    uint16_t                  service_idx    = 0U;
    uint16_t                  eventgroup_idx = 0U;
    someip_result_t           res            = SOMEIP_RES_OK;

    /* Unknown Service ID, Instance ID, Major Version or Eventgroup ID: entry ignored [PRS_SOMEIPSD_00126] .. [00129] */
    if (!prv_find_eventgroup(p_sd, p_entry, &service_idx, &eventgroup_idx)) {
        /* No answer */
        return SOMEIP_RES_OK;
    }

    /* Service not offered now (Down, Initial Wait): not accepted [PRS_SOMEIPSD_00566] (design) */
    phase = p_sd->cfg.p_states[service_idx].phase;
    if ((SOMEIP_SD_PHASE_REPETITION != phase) && (SOMEIP_SD_PHASE_MAIN != phase)) {
        /* Nack */
        return prv_send_subscribe_ack(p_sd, p_entry, SOMEIP_SD_TTL_STOP, p_peer);
    }

    /* Options checked, UDP endpoint required [PRS_SOMEIPSD_00130] [00810]; failed check -> Nack [00234] */
    if (SOMEIP_RES_OK != prv_get_udp_endpoint(p_msg, p_entry, &client)) {
        /* Nack */
        return prv_send_subscribe_ack(p_sd, p_entry, SOMEIP_SD_TTL_STOP, p_peer);
    }

    /* Already subscribed: renewal, only the TTL is updated, no initial events [PRS_SOMEIPSD_00121] */
    p_sub = prv_find_subscription(p_sd, service_idx, eventgroup_idx, &client);
    if (NULL != p_sub) {
        prv_set_expiry(p_sub, p_entry, now_ms);

        /* Ack */
        return prv_send_subscribe_ack(p_sd, p_entry, p_entry->ttl_s, p_peer);
    }

    /* New subscription needs a free entry [PRS_SOMEIPSD_00132]; none -> Nack [00234] */
    p_sub = prv_get_free_subscription(p_sd);
    if (NULL == p_sub) {
        /* Nack */
        return prv_send_subscribe_ack(p_sd, p_entry, SOMEIP_SD_TTL_STOP, p_peer);
    }

    p_sub->client_endpoint = client;
    p_sub->service_idx     = service_idx;
    p_sub->eventgroup_idx  = eventgroup_idx;
    p_sub->used            = 1U;
    prv_set_expiry(p_sub, p_entry, now_ms);

    /* Ack first: initial events of fields follow the Ack [PRS_SOMEIPSD_00123] [00464] */
    res = prv_send_subscribe_ack(p_sd, p_entry, p_entry->ttl_s, p_peer);

    /* Publisher could not take every event: undo, and a Nack withdraws the Ack (design, the client ends unsubscribed) */
    if (!prv_add_events(p_sd, p_sub)) {
        prv_remove_subscription(p_sd, p_sub);

        /* Nack */
        return prv_send_subscribe_ack(p_sd, p_entry, SOMEIP_SD_TTL_STOP, p_peer);
    }

    /* Result of the Ack */
    return res;
}

static void prv_handle_stop_subscribe(INOUT someip_sd_t *p_sd, IN someip_sd_message_t *p_msg, IN someip_sd_entry_t *p_entry) {
    someip_sd_subscription_t *p_sub          = NULL;
    someip_endpoint_t         client         = {0};
    uint16_t                  service_idx    = 0U;
    uint16_t                  eventgroup_idx = 0U;

    /* Unknown IDs: entry ignored [PRS_SOMEIPSD_00126] .. [00129]. The StopSubscribe references the same options as
     * the Subscribe [00574]: without a usable UDP endpoint it matches no subscription */
    if (!prv_find_eventgroup(p_sd, p_entry, &service_idx, &eventgroup_idx) ||
        (SOMEIP_RES_OK != prv_get_udp_endpoint(p_msg, p_entry, &client))) {
        /* Ignored */
        return;
    }

    /* Events stop for this client, no answer (Figure 5.24, receive(StopSubscribeEventgroup) / disableEvents()) */
    p_sub = prv_find_subscription(p_sd, service_idx, eventgroup_idx, &client);
    if (NULL != p_sub) {
        prv_remove_subscription(p_sd, p_sub);
    }
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/* Building blocks ***************************************************************************************************************/

someip_result_t SOMEIP_SD_DecodeMessage(IN uint8_t *p_payload, IN uint32_t payload_len, OUT someip_sd_message_t *p_msg) {
    uint32_t entries_len = 0U;
    uint32_t options_len = 0U;
    uint32_t ofs_options = 0U;

    /* Check NULL */
    if ((NULL == p_payload) || (NULL == p_msg)) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Check room for an empty SD message [PRS_SOMEIPSD_00125] */
    if ((uint32_t)SOMEIP_SD_PAYLOAD_MIN > payload_len) {
        /* Too short, discard the whole message */
        return SOMEIP_RES_E_MALFORMED;
    }

    /* Decode Length of Entries [PRS_SOMEIPSD_00265] */
    entries_len = SOMEIP_ReadU32Be(&p_payload[SOMEIP_SD_OFS_ENTRIES_LENGTH]);

    /* Check Entries Array and Length of Options fit, written as a subtraction: no overflow [PRS_SOMEIPSD_00803] */
    if (entries_len > (payload_len - (uint32_t)SOMEIP_SD_PAYLOAD_MIN)) {
        /* Entries Array exceeds the message, discard */
        return SOMEIP_RES_E_MALFORMED;
    }

    /* Check whole entries only (design choice, no spec ID: an entry is always 16 bytes [PRS_SOMEIPSD_00268]) */
    if (0U != (entries_len % (uint32_t)SOMEIP_SD_ENTRY_SIZE)) {
        /* Partial entry, discard */
        return SOMEIP_RES_E_MALFORMED;
    }

    /* Decode Length of Options, right after the Entries Array */
    ofs_options = (uint32_t)SOMEIP_SD_OFS_ENTRIES + entries_len;
    options_len = SOMEIP_ReadU32Be(&p_payload[ofs_options]);

    /* Check Options Array fits (design choice, same idea as [PRS_SOMEIPSD_00803]) */
    if (options_len > (payload_len - (uint32_t)SOMEIP_SD_PAYLOAD_MIN - entries_len)) {
        /* Options Array exceeds the message, discard */
        return SOMEIP_RES_E_MALFORMED;
    }

    /* Fill the zero-copy view */
    p_msg->flags       = p_payload[SOMEIP_SD_OFS_FLAGS];
    p_msg->p_entries   = &p_payload[SOMEIP_SD_OFS_ENTRIES];
    p_msg->entries_len = entries_len;
    p_msg->p_options   = &p_payload[ofs_options + (uint32_t)SOMEIP_SD_ARRAY_LENGTH_SIZE];
    p_msg->options_len = options_len;

    /* Message view is valid */
    return SOMEIP_RES_OK;
}

someip_result_t SOMEIP_SD_DecodeEntry(IN uint8_t *p_raw, OUT someip_sd_entry_t *p_entry) {
    /* Check NULL */
    if ((NULL == p_raw) || (NULL == p_entry)) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Clear the output: fields the Type does not use stay 0 */
    (void)memset(p_entry, 0, sizeof(someip_sd_entry_t));

    /* Common part, byte 0..11 [PRS_SOMEIPSD_00268] [00270] */
    /* Type Field */
    p_entry->type = p_raw[SOMEIP_SD_ENTRY_OFS_TYPE];

    /* Index First Option Run */
    p_entry->index1 = p_raw[SOMEIP_SD_ENTRY_OFS_INDEX1];

    /* Index Second Option Run */
    p_entry->index2 = p_raw[SOMEIP_SD_ENTRY_OFS_INDEX2];

    /* Number of Options 1 (high nibble) and Number of Options 2 (low nibble) */
    p_entry->num_opt1 = (uint8_t)(p_raw[SOMEIP_SD_ENTRY_OFS_NUM_OPTS] >> SOMEIP_SD_NUM_OPT1_SHIFT);
    p_entry->num_opt2 = (uint8_t)(p_raw[SOMEIP_SD_ENTRY_OFS_NUM_OPTS] & SOMEIP_SD_NUM_OPT_MASK);

    /* Service-ID */
    p_entry->service_id = SOMEIP_ReadU16Be(&p_raw[SOMEIP_SD_ENTRY_OFS_SERVICE_ID]);

    /* Instance ID */
    p_entry->instance_id = SOMEIP_ReadU16Be(&p_raw[SOMEIP_SD_ENTRY_OFS_INSTANCE_ID]);

    /* Major Version */
    p_entry->major_version = p_raw[SOMEIP_SD_ENTRY_OFS_MAJOR_VERSION];

    /* TTL is 24 bit: read 4 bytes from Major Version, then mask away the Major byte */
    p_entry->ttl_s = SOMEIP_ReadU32Be(&p_raw[SOMEIP_SD_ENTRY_OFS_MAJOR_VERSION]) & SOMEIP_SD_TTL_MASK;

    /* Last 4 bytes depend on the Type */
    switch (p_entry->type) {
        /* Service entry: Minor Version [PRS_SOMEIPSD_00268] */
        case SOMEIP_SD_ENTRY_FIND_SERVICE:
        case SOMEIP_SD_ENTRY_OFFER_SERVICE:
            p_entry->minor_version = SOMEIP_ReadU32Be(&p_raw[SOMEIP_SD_ENTRY_OFS_MINOR_VERSION]);
            break;

        /* Eventgroup entry: Reserved 12 bit ignored, Counter 4 bit, Eventgroup ID [PRS_SOMEIPSD_00270] */
        case SOMEIP_SD_ENTRY_SUBSCRIBE:
        case SOMEIP_SD_ENTRY_SUBSCRIBE_ACK:
            p_entry->counter       = (uint8_t)(p_raw[SOMEIP_SD_ENTRY_OFS_COUNTER] & SOMEIP_SD_COUNTER_MASK);
            p_entry->eventgroup_id = SOMEIP_ReadU16Be(&p_raw[SOMEIP_SD_ENTRY_OFS_EVENTGROUP_ID]);
            break;

        /* Unknown Type: only the common part is decoded, the caller ignores the entry [PRS_SOMEIPSD_00841] */
        default:
            break;
    }

    /* Entry decoded */
    return SOMEIP_RES_OK;
}

someip_result_t SOMEIP_SD_EncodeEntry(IN someip_sd_entry_t *p_entry, OUT uint8_t *p_raw) {
    /* Check NULL */
    if ((NULL == p_raw) || (NULL == p_entry)) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Clear the output: Reserved bits and fields the Type does not use are sent as 0 */
    (void)memset(p_raw, 0, (size_t)SOMEIP_SD_ENTRY_SIZE);

    /* Common part, byte 0..11 [PRS_SOMEIPSD_00268] [00270] */
    /* Type Field */
    p_raw[SOMEIP_SD_ENTRY_OFS_TYPE] = p_entry->type;
    /* Index First Option Run */
    p_raw[SOMEIP_SD_ENTRY_OFS_INDEX1] = p_entry->index1;

    /* Index Second Option Run */
    p_raw[SOMEIP_SD_ENTRY_OFS_INDEX2] = p_entry->index2;

    /* Number of Options 1 (high nibble) and Number of Options 2 (low nibble) */
    p_raw[SOMEIP_SD_ENTRY_OFS_NUM_OPTS] = (uint8_t)(((p_entry->num_opt1 & SOMEIP_SD_NUM_OPT_MASK) << SOMEIP_SD_NUM_OPT1_SHIFT) |
                                                    (p_entry->num_opt2 & SOMEIP_SD_NUM_OPT_MASK));

    /* Service-ID */
    SOMEIP_WriteU16Be(&p_raw[SOMEIP_SD_ENTRY_OFS_SERVICE_ID], p_entry->service_id);

    /* Instance ID */
    SOMEIP_WriteU16Be(&p_raw[SOMEIP_SD_ENTRY_OFS_INSTANCE_ID], p_entry->instance_id);

    /* TTL is 24 bit: write 4 bytes from Major Version, the Major byte is written right after */
    SOMEIP_WriteU32Be(&p_raw[SOMEIP_SD_ENTRY_OFS_MAJOR_VERSION], p_entry->ttl_s & SOMEIP_SD_TTL_MASK);

    /* Major Version, after the TTL: the 4 byte write above overwrites this byte */
    p_raw[SOMEIP_SD_ENTRY_OFS_MAJOR_VERSION] = p_entry->major_version;

    /* Last 4 bytes depend on the Type */
    switch (p_entry->type) {
        /* Service entry: Minor Version [PRS_SOMEIPSD_00268] */
        case SOMEIP_SD_ENTRY_FIND_SERVICE:
        case SOMEIP_SD_ENTRY_OFFER_SERVICE:
            SOMEIP_WriteU32Be(&p_raw[SOMEIP_SD_ENTRY_OFS_MINOR_VERSION], p_entry->minor_version);
            break;

        /* Eventgroup entry: Reserved 12 bit stay 0, Counter 4 bit, Eventgroup ID [PRS_SOMEIPSD_00270] */
        case SOMEIP_SD_ENTRY_SUBSCRIBE:
        case SOMEIP_SD_ENTRY_SUBSCRIBE_ACK:
            p_raw[SOMEIP_SD_ENTRY_OFS_COUNTER] = (uint8_t)(p_entry->counter & SOMEIP_SD_COUNTER_MASK);
            SOMEIP_WriteU16Be(&p_raw[SOMEIP_SD_ENTRY_OFS_EVENTGROUP_ID], p_entry->eventgroup_id);
            break;

        /* Unknown Type: bytes 12..15 stay 0 */
        default:
            break;
    }

    /* Entry encoded */
    return SOMEIP_RES_OK;
}

someip_result_t SOMEIP_SD_DecodeOption(IN someip_sd_message_t *p_msg, IN uint8_t option_idx, OUT someip_sd_option_t *p_option) {
    uint8_t const *p_opt     = NULL; /* Option being decoded */
    uint32_t       offset    = 0U;   /* Position of the current option, from p_msg->p_options */
    uint32_t       remaining = 0U;   /* Bytes left in the Options Array: options_len - offset */
    uint16_t       opt_len   = 0U;   /* Length field of the current option */
    uint16_t       idx       = 0U;   /* uint16_t: "idx <= 255" must not wrap around */

    /* Check NULL */
    if ((NULL == p_msg) || (NULL == p_option)) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Clear the output: endpoint stays 0 for non IPv4 types */
    (void)memset(p_option, 0, sizeof(someip_sd_option_t));

    /* Walk option by option: the index is an ordinal and options have different sizes [PRS_SOMEIPSD_00833] */
    for (idx = 0U; idx <= (uint16_t)option_idx; idx++) {
        /* Never negative: the fit check below runs before every jump, so offset <= options_len */
        remaining = p_msg->options_len - offset;

        /* End of the array reached before option number option_idx */
        if (0U == remaining) {
            /* Option does not exist */
            return SOMEIP_RES_E_NOT_FOUND;
        }

        /* Need Length and Type before reading them [PRS_SOMEIPSD_00273] */
        if ((uint32_t)SOMEIP_SD_OPT_HEADER_SIZE > remaining) {
            /* Truncated option header */
            return SOMEIP_RES_E_MALFORMED;
        }

        /* Length counts from the Discardable byte to the end of the option */
        opt_len = SOMEIP_ReadU16Be(&p_msg->p_options[offset + (uint32_t)SOMEIP_SD_OPT_OFS_LENGTH]);

        /* Length 0 has no Discardable byte (design choice); option must fit, written as a subtraction: no overflow */
        if ((0U == opt_len) || ((uint32_t)opt_len > (remaining - (uint32_t)SOMEIP_SD_OPT_HEADER_SIZE))) {
            /* Option exceeds the Options Array */
            return SOMEIP_RES_E_MALFORMED;
        }

        /* Not the wanted option yet: jump over Length, Type and the Length bytes */
        if (idx < (uint16_t)option_idx) {
            offset += (uint32_t)SOMEIP_SD_OPT_HEADER_SIZE + (uint32_t)opt_len;
        }
    }

    /* Common part [PRS_SOMEIPSD_00273] [00275] */
    p_opt                    = &p_msg->p_options[offset];
    p_option->p_raw          = p_opt;
    p_option->length         = opt_len;
    p_option->type           = p_opt[SOMEIP_SD_OPT_OFS_TYPE];
    p_option->is_discardable = (0U != (p_opt[SOMEIP_SD_OPT_OFS_DISCARDABLE] & SOMEIP_SD_OPT_DISCARDABLE)) ? 1U : 0U;

    /* Endpoint part, only for the IPv4 types [PRS_SOMEIPSD_00307] [00326] [00552] */
    switch (p_option->type) {
        /* Same 12 byte layout for the three types (Figure 5.9) */
        case SOMEIP_SD_OPT_IPV4_ENDPOINT:
        case SOMEIP_SD_OPT_IPV4_MULTICAST:
        case SOMEIP_SD_OPT_IPV4_SD_ENDPOINT:
            /* Length must match the Type [PRS_SOMEIPSD_00130] */
            if ((uint16_t)SOMEIP_SD_OPT_IPV4_LENGTH != opt_len) {
                /* Wrong Length for an IPv4 option */
                return SOMEIP_RES_E_MALFORMED;
            }

            /* L4-Proto (IANA value on the wire) to someip_transport_t [PRS_SOMEIPSD_00130] */
            switch (p_opt[SOMEIP_SD_OPT_OFS_L4_PROTO]) {
                /* UDP */
                case SOMEIP_SD_L4_PROTO_UDP:
                    p_option->endpoint.transport = SOMEIP_TRANSPORT_UDP;
                    break;

                /* TCP */
                case SOMEIP_SD_L4_PROTO_TCP:
                    p_option->endpoint.transport = SOMEIP_TRANSPORT_TCP;
                    break;

                /* Invalid L4-Proto */
                default:
                    return SOMEIP_RES_E_MALFORMED;
            }

            /* Multicast and SD Endpoint allow UDP only [PRS_SOMEIPSD_00326] [00552] */
            if ((SOMEIP_SD_OPT_IPV4_ENDPOINT != p_option->type) && (SOMEIP_TRANSPORT_UDP != p_option->endpoint.transport)) {
                /* TCP is not allowed for this Type */
                return SOMEIP_RES_E_MALFORMED;
            }

            /* IPv4 address is already in network order: copy without swap. Reserved byte is ignored */
            (void)memcpy(p_option->endpoint.ipv4, &p_opt[SOMEIP_SD_OPT_OFS_IPV4_ADDR], (size_t)SOMEIP_IPV4_ADDR_SIZE);

            /* Port: big-endian on the wire, host order in the struct */
            p_option->endpoint.port = SOMEIP_ReadU16Be(&p_opt[SOMEIP_SD_OPT_OFS_PORT]);
            break;

        /* Other types: only the common part, the caller applies the DF rule [PRS_SOMEIPSD_00231] */
        default:
            break;
    }

    /* Option decoded */
    return SOMEIP_RES_OK;
}

someip_result_t SOMEIP_SD_EncodeIpv4Option(IN uint8_t type, IN someip_endpoint_t *p_endpoint, OUT uint8_t *p_raw) {
    uint8_t l4_proto = 0U; /* L4-Proto byte, IANA value */

    /* Check NULL */
    if ((NULL == p_endpoint) || (NULL == p_raw)) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Only the three IPv4 types share this layout (Figure 5.9) */
    switch (type) {
        /* Valid types */
        case SOMEIP_SD_OPT_IPV4_ENDPOINT:
        case SOMEIP_SD_OPT_IPV4_MULTICAST:
        case SOMEIP_SD_OPT_IPV4_SD_ENDPOINT:
            break;

        /* Not an IPv4 option */
        default:
            return SOMEIP_RES_E_PARAM;
    }

    /* L4-Proto: someip_transport_t to IANA value, checked before writing so p_raw is untouched on error */
    switch (p_endpoint->transport) {
        /* UDP */
        case SOMEIP_TRANSPORT_UDP:
            l4_proto = (uint8_t)SOMEIP_SD_L4_PROTO_UDP;
            break;

        /* TCP */
        case SOMEIP_TRANSPORT_TCP:
            l4_proto = (uint8_t)SOMEIP_SD_L4_PROTO_TCP;
            break;

        /* Unknown transport */
        default:
            return SOMEIP_RES_E_PARAM;
    }

    /* Multicast and SD Endpoint allow UDP only [PRS_SOMEIPSD_00326] [00552] */
    if (((uint8_t)SOMEIP_SD_OPT_IPV4_ENDPOINT != type) && ((uint8_t)SOMEIP_SD_L4_PROTO_UDP != l4_proto)) {
        /* TCP is not allowed for this Type */
        return SOMEIP_RES_E_PARAM;
    }

    /* Clear: Discardable flag = 0 [PRS_SOMEIPSD_00307], Reserved = 0 */
    (void)memset(p_raw, 0, (size_t)SOMEIP_SD_OPT_IPV4_SIZE);

    /* Length: NOT counting Length and Type, so 9 [PRS_SOMEIPSD_00307] */
    SOMEIP_WriteU16Be(&p_raw[SOMEIP_SD_OPT_OFS_LENGTH], (uint16_t)SOMEIP_SD_OPT_IPV4_LENGTH);

    /* Type */
    p_raw[SOMEIP_SD_OPT_OFS_TYPE] = type;

    /* IPv4 address: already in network order, copy without swap */
    (void)memcpy(&p_raw[SOMEIP_SD_OPT_OFS_IPV4_ADDR], p_endpoint->ipv4, (size_t)SOMEIP_IPV4_ADDR_SIZE);

    /* L4-Proto */
    p_raw[SOMEIP_SD_OPT_OFS_L4_PROTO] = l4_proto;

    /* Port: host order to big-endian */
    SOMEIP_WriteU16Be(&p_raw[SOMEIP_SD_OPT_OFS_PORT], p_endpoint->port);

    /* Option encoded */
    return SOMEIP_RES_OK;
}

someip_session_id_t SOMEIP_SD_TxSessionNext(INOUT someip_sd_tx_session_t *p_session, OUT uint8_t *p_flags) {
    someip_session_id_t id = SOMEIP_SESSION_ID_INACTIVE;

    /* Check NULL */
    if ((NULL == p_session) || (NULL == p_flags)) {
        /* Invalid parameter: 0 is never a valid Session ID [PRS_SOMEIPSD_00159] */
        return SOMEIP_SESSION_ID_INACTIVE;
    }

    /* Relation never started (still 0): start as after power-on, 0 must never be sent [PRS_SOMEIPSD_00158] [00159] */
    if ((someip_session_id_t)SOMEIP_SESSION_ID_INACTIVE == p_session->session_id) {
        p_session->session_id = SOMEIP_SESSION_ID_MIN;
        p_session->reboot     = 1U;
    }

    /* Take the values for this message; Unicast flag always 1, other bits 0 [PRS_SOMEIPSD_00540] [00702] */
    id       = p_session->session_id;
    *p_flags = (uint8_t)SOMEIP_SD_FLAG_UNICAST;

    /* Reboot flag until the first wrap around [PRS_SOMEIPSD_00255] */
    if (0U != p_session->reboot) {
        *p_flags |= (uint8_t)SOMEIP_SD_FLAG_REBOOT;
    }

    /* Advance for the next message [PRS_SOMEIPSD_00157] */
    if ((someip_session_id_t)SOMEIP_SESSION_ID_MAX == id) {
        /* Wrap around: back to 1, never 0 [PRS_SOMEIPSD_00158] [00159]; Reboot flag off from now on [00255] */
        p_session->session_id = SOMEIP_SESSION_ID_MIN;
        p_session->reboot     = 0U;
    }
    else {
        /* Count up */
        p_session->session_id = (someip_session_id_t)(id + 1U);
    }

    /* Session ID for the SOME/IP header */
    return id;
}

bool SOMEIP_SD_IsRebootDetected(INOUT someip_sd_rx_session_t *p_old, IN uint8_t flags, IN someip_session_id_t session_id) {
    bool    is_detected          = false;
    bool    is_flag_set_again    = false; /* Rule 1 of [PRS_SOMEIPSD_00258] */
    bool    is_session_restarted = false; /* Rule 2 of [PRS_SOMEIPSD_00258] */
    uint8_t new_reboot           = 0U;

    /* Check NULL */
    if (NULL == p_old) {
        /* Invalid parameter: nothing to compare */
        return false;
    }

    /* Reboot flag of the received message, other flag bits ignored [PRS_SOMEIPSD_00702] */
    new_reboot = (0U != (flags & (uint8_t)SOMEIP_SD_FLAG_REBOOT)) ? 1U : 0U;

    /* Rule 1: old.reboot == 0 and new.reboot == 1 [PRS_SOMEIPSD_00258] */
    is_flag_set_again = (bool)((0U == p_old->reboot) && (1U == new_reboot));

    /* Rule 2: old.reboot == 1 and new.reboot == 1 and old.session_id >= new.session_id [PRS_SOMEIPSD_00258] */
    is_session_restarted = (bool)((1U == p_old->reboot) && (1U == new_reboot) && (p_old->session_id >= session_id));

    /* First message on this relation has nothing to compare with: never a reboot (design choice, no spec ID) */
    is_detected = (bool)((0U != p_old->is_valid) && (is_flag_set_again || is_session_restarted));

    /* Store the new values as "old" for the next message, also after a reboot */
    p_old->session_id = session_id;
    p_old->reboot     = new_reboot;
    p_old->is_valid   = 1U;

    /* Result */
    return is_detected;
}

/* SD server *********************************************************************************************************************/

someip_result_t SOMEIP_SD_Init(OUT someip_sd_t *p_sd, IN someip_sd_cfg_t *p_cfg) {
    uint16_t idx;

    /* Instance, configuration and callbacks are mandatory */
    if ((NULL == p_sd) || (NULL == p_cfg) || (NULL == p_cfg->send) || (NULL == p_cfg->rand) || (NULL == p_cfg->p_tx_buf)) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Every table needs storage for its entries */
    if (!prv_is_table_valid(p_cfg->p_services, p_cfg->service_len) || !prv_is_table_valid(p_cfg->p_states, p_cfg->service_len) ||
        !prv_is_table_valid(p_cfg->p_subs, p_cfg->sub_len) || !prv_is_table_valid(p_cfg->p_peers, p_cfg->peer_len)) {
        /* Table missing */
        return SOMEIP_RES_E_PARAM;
    }

    /* The transmit area must hold one Offer message, the largest message SD builds */
    if ((uint32_t)SOMEIP_SD_OFFER_MSG_SIZE > p_cfg->tx_buf_size) {
        /* Too small */
        return SOMEIP_RES_E_PARAM;
    }

    /* Timing ranges must not be reversed */
    if (!prv_is_timing_cfg_valid(&p_cfg->timing)) {
        /* Invalid configuration */
        return SOMEIP_RES_E_PARAM;
    }

    /* Check every offered service: reserved identifiers (chapter 5.1.7), TTL, endpoint, eventgroups */
    for (idx = 0U; idx < p_cfg->service_len; idx++) {
        /* One invalid service rejects the whole configuration */
        if (!prv_is_service_cfg_valid(&p_cfg->p_services[idx], p_cfg->p_pub, &p_cfg->timing)) {
            /* Invalid configuration */
            return SOMEIP_RES_E_PARAM;
        }
    }

    /* All checks passed: from here on *p_sd is written */
    p_sd->cfg        = *p_cfg;
    p_sd->is_link_up = 0U;

    /* Every service starts in the Down phase, no subscription and no peer is known */
    if (0U != p_cfg->service_len) {
        (void)memset(p_cfg->p_states, 0, (size_t)p_cfg->service_len * sizeof(someip_sd_service_state_t));
    }

    /* Clear the subscription table */
    if (0U != p_cfg->sub_len) {
        (void)memset(p_cfg->p_subs, 0, (size_t)p_cfg->sub_len * sizeof(someip_sd_subscription_t));
    }

    /* Clear the peer table */
    if (0U != p_cfg->peer_len) {
        (void)memset(p_cfg->p_peers, 0, (size_t)p_cfg->peer_len * sizeof(someip_sd_peer_t));
    }

    /* Multicast relation after power-on: first message has Session ID 1 and Reboot 1 [PRS_SOMEIPSD_00158] [00255].
     * A new peer's tx_unicast is cleared to 0 with the peer table; SOMEIP_SD_TxSessionNext() starts it the same way */
    p_sd->tx_multicast.session_id = SOMEIP_SESSION_ID_MIN;
    p_sd->tx_multicast.reboot     = 1U;

    /* SD ready */
    return SOMEIP_RES_OK;
}

someip_result_t SOMEIP_SD_SetLinkState(INOUT someip_sd_t *p_sd, IN bool is_link_up, IN uint32_t now_ms) {
    uint8_t  new_link = is_link_up ? 1U : 0U;
    uint16_t idx      = 0U;

    /* Instance is mandatory */
    if (NULL == p_sd) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Same state reported again (e.g. driver polling): a running service must not restart its phases */
    if (new_link == p_sd->is_link_up) {
        /* Nothing changed */
        return SOMEIP_RES_OK;
    }

    p_sd->is_link_up = new_link;

    /* Link up: every service the application made available enters the Initial Wait Phase [PRS_SOMEIPSD_00133] */
    if (is_link_up) {
        for (idx = 0U; idx < p_sd->cfg.service_len; idx++) {
            /* A service not available yet waits for SOMEIP_SD_SetServiceState() (Note after [PRS_SOMEIPSD_00133]) */
            if (0U != p_sd->cfg.p_states[idx].is_up) {
                prv_enter_initial_wait(p_sd, idx, now_ms);
            }
        }

        /* Services started */
        return SOMEIP_RES_OK;
    }

    /* Link down: every service enters the Down Phase, timers cleared, no StopOffer [PRS_SOMEIPSD_00751], Figure 5.16.
     * is_up is kept: the service re-enters Initial Wait at the next link up if it is still available */
    for (idx = 0U; idx < p_sd->cfg.service_len; idx++) {
        p_sd->cfg.p_states[idx].phase = SOMEIP_SD_PHASE_DOWN;
    }

    /* No event can reach a client now, and the client drops its side too [PRS_SOMEIPSD_00752]: it subscribes again
     * after the next Offer [PRS_SOMEIPSD_00582]. Session counters are kept: a lost link is not a reboot [00255] */
    for (idx = 0U; idx < p_sd->cfg.sub_len; idx++) {
        /* Only entries that hold a subscription */
        if (0U != p_sd->cfg.p_subs[idx].used) {
            prv_remove_subscription(p_sd, &p_sd->cfg.p_subs[idx]);
        }
    }

    /* Services stopped */
    return SOMEIP_RES_OK;
}

someip_result_t SOMEIP_SD_SetServiceState(INOUT someip_sd_t *p_sd, IN uint16_t service_idx, IN bool is_up,
                                          IN uint32_t now_ms) {
    someip_sd_service_state_t *p_state   = NULL;
    someip_sd_phase_t          old_phase = SOMEIP_SD_PHASE_DOWN;
    uint8_t                    new_up    = is_up ? 1U : 0U;
    uint16_t                   idx       = 0U;

    /* Instance is mandatory */
    if (NULL == p_sd) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Only configured services */
    if (service_idx >= p_sd->cfg.service_len) {
        /* Unknown service */
        return SOMEIP_RES_E_NOT_FOUND;
    }

    p_state = &p_sd->cfg.p_states[service_idx];

    /* Same state reported again: no restart of the phases, no second StopOffer */
    if (new_up == p_state->is_up) {
        /* Nothing changed */
        return SOMEIP_RES_OK;
    }

    p_state->is_up = new_up;

    /* Service up: Initial Wait only when the link is up too [PRS_SOMEIPSD_00133], else SOMEIP_SD_SetLinkState() starts it */
    if (is_up) {
        /* Link up as well */
        if (0U != p_sd->is_link_up) {
            prv_enter_initial_wait(p_sd, service_idx, now_ms);
        }

        /* Service available */
        return SOMEIP_RES_OK;
    }

    /* Service down: Down Phase, timers cleared (Figure 5.16) */
    old_phase      = p_state->phase;
    p_state->phase = SOMEIP_SD_PHASE_DOWN;

    /* Subscriptions of this service are deleted [PRS_SOMEIPSD_00428]. Done before the StopOffer, so no event
     * follows the StopOffer */
    for (idx = 0U; idx < p_sd->cfg.sub_len; idx++) {
        /* Only used entries of this service */
        if ((0U != p_sd->cfg.p_subs[idx].used) && (service_idx == p_sd->cfg.p_subs[idx].service_idx)) {
            prv_remove_subscription(p_sd, &p_sd->cfg.p_subs[idx]);
        }
    }

    /* StopOffer only if an Offer was sent, i.e. in the Repetition and Main Phase [PRS_SOMEIPSD_00427].
     * Multicast, so every client learns it; the state above is changed even if the send fails */
    if ((SOMEIP_SD_PHASE_REPETITION == old_phase) || (SOMEIP_SD_PHASE_MAIN == old_phase)) {
        /* Send StopOffer */
        return prv_send_offer(p_sd, service_idx, SOMEIP_SD_TTL_STOP, &p_sd->cfg.multicast_endpoint, &p_sd->tx_multicast);
    }

    /* Nothing offered yet (Initial Wait) or link down: nothing to stop */
    return SOMEIP_RES_OK;
}

someip_result_t SOMEIP_SD_ProcessMessage(INOUT someip_sd_t *p_sd, IN someip_message_t *p_rx, IN someip_endpoint_t *p_src,
                                         IN bool is_multicast, IN uint32_t now_ms) {
    someip_sd_message_t     msg;
    someip_sd_entry_t       entry;
    someip_sd_peer_t       *p_peer        = NULL;
    someip_sd_rx_session_t *p_rx_session  = NULL;
    someip_result_t         res           = SOMEIP_RES_OK;
    someip_result_t         last_err      = SOMEIP_RES_OK;
    uint32_t                ofs           = 0U;
    bool                    is_unicast_ok = false;

    /* Instance, message and source are mandatory */
    if ((NULL == p_sd) || (NULL == p_rx) || (NULL == p_src)) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Link down: no service is offered and no answer can be sent */
    if (0U == p_sd->is_link_up) {
        /* Ignored */
        return SOMEIP_RES_OK;
    }

    /* SD header, Entries and Options arrays [PRS_SOMEIPSD_00125] [00803] */
    if (SOMEIP_RES_OK != SOMEIP_SD_DecodeMessage(p_rx->p_payload, p_rx->payload_len, &msg)) {
        /* Discarded without further action */
        return SOMEIP_RES_E_MALFORMED;
    }

    /* Sender, known by its SD endpoint [PRS_SOMEIPSD_00549] */
    p_peer = prv_get_peer(p_sd, &msg, p_src);
    if (NULL == p_peer) {
        /* Peer table full: no session state to check or answer with */
        return SOMEIP_RES_E_NO_SPACE;
    }

    /* Reboot check on the relation the message came in on [PRS_SOMEIPSD_00258] [00631]. A rebooted client forgot
     * its subscriptions: remove them before its entries are handled */
    p_rx_session = is_multicast ? &p_peer->rx_multicast : &p_peer->rx_unicast;
    if (SOMEIP_SD_IsRebootDetected(p_rx_session, msg.flags, p_rx->header.session_id)) {
        prv_remove_peer_subscriptions(p_sd, p_peer);
    }

    /* Unicast flag 0: the sender cannot receive unicast, its entries get no answer [PRS_SOMEIPSD_00843] */
    is_unicast_ok = (bool)(0U != (msg.flags & (uint8_t)SOMEIP_SD_FLAG_UNICAST));

    /* Entries in the order they arrive [PRS_SOMEIPSD_00263]: StopSubscribe + Subscribe gives initial events [00122] */
    for (ofs = 0U; ofs < msg.entries_len; ofs += (uint32_t)SOMEIP_SD_ENTRY_SIZE) {
        /* Cannot fail: both pointers are valid */
        (void)SOMEIP_SD_DecodeEntry(&msg.p_entries[ofs], &entry);
        res = SOMEIP_RES_OK;

        /* Server side entries only; Offer and Ack are for clients, unknown types are ignored [PRS_SOMEIPSD_00841] */
        switch (entry.type) {
            /* Find Service */
            case SOMEIP_SD_ENTRY_FIND_SERVICE:
                /* Answered only if the sender takes unicast */
                if (is_unicast_ok) {
                    res = prv_handle_find(p_sd, &entry, p_peer, is_multicast, now_ms);
                }
                break;

            /* Subscribe Eventgroup, TTL 0 = Stop Subscribe Eventgroup [PRS_SOMEIPSD_00389] */
            case SOMEIP_SD_ENTRY_SUBSCRIBE:
                /* StopSubscribe needs no answer */
                if (SOMEIP_SD_TTL_STOP == entry.ttl_s) {
                    prv_handle_stop_subscribe(p_sd, &msg, &entry);
                }
                /* Subscribe: the Ack / Nack is unicast */
                else if (is_unicast_ok) {
                    res = prv_handle_subscribe(p_sd, &msg, &entry, p_peer, now_ms);
                }
                /* No answer possible */
                else {
                    /* Ignored */
                }
                break;

            /* Other types */
            default:
                break;
        }

        /* Remember the error, go on with the next entry */
        if (SOMEIP_RES_OK != res) {
            last_err = res;
        }
    }

    /* OK or the last send error */
    return last_err;
}

someip_result_t SOMEIP_SD_MainFunction(INOUT someip_sd_t *p_sd, IN uint32_t now_ms) {
    someip_sd_subscription_t  *p_sub    = NULL;
    someip_sd_service_state_t *p_state  = NULL;
    someip_result_t            res      = SOMEIP_RES_OK;
    someip_result_t            last_err = SOMEIP_RES_OK;
    uint16_t                   idx      = 0U;

    /* Instance is mandatory */
    if (NULL == p_sd) {
        /* Invalid parameter */
        return SOMEIP_RES_E_PARAM;
    }

    /* Subscriptions whose TTL ran out: events stop (server Pub/Sub state machine, TTL_expired / disableEvents()).
     * TTL 0xFFFFFF never runs out [PRS_SOMEIPSD_00268] */
    for (idx = 0U; idx < p_sd->cfg.sub_len; idx++) {
        p_sub = &p_sd->cfg.p_subs[idx];

        /* Only used, finite and expired entries */
        if ((0U != p_sub->used) && (0U == p_sub->is_infinite) && prv_is_due(now_ms, p_sub->expire_ms)) {
            prv_remove_subscription(p_sd, p_sub);
        }
    }

    /* Delayed answers, then phase timers of the offered services (Figure 5.16). A send error does not stop the others */
    for (idx = 0U; idx < p_sd->cfg.service_len; idx++) {
        p_state = &p_sd->cfg.p_states[idx];

        /* Answer to a multicast Find, REQUEST_RESPONSE_DELAY after it [PRS_SOMEIPSD_00417] */
        if ((0U != p_state->is_answer_pending) && prv_is_due(now_ms, p_state->answer_due_ms)) {
            res = prv_run_answer(p_sd, idx, now_ms);

            /* Remember the error */
            if (SOMEIP_RES_OK != res) {
                last_err = res;
            }
        }

        /* Down Phase has no timer; the others act when their timer expired */
        if ((SOMEIP_SD_PHASE_DOWN != p_state->phase) && prv_is_due(now_ms, p_state->timer_ms)) {
            res = prv_run_phase(p_sd, idx, now_ms);

            /* Remember the error, go on with the next service */
            if (SOMEIP_RES_OK != res) {
                last_err = res;
            }
        }
    }

    /* OK or the last send error */
    return last_err;
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/
