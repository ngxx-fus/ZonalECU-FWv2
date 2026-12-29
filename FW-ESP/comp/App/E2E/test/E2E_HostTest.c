/********************************************************************************************************************************
 * @file E2E_HostTest.c
 * @ingroup ZonalECU_FWv2
 * @brief Host test of the E2E component (runs on the laptop, not on the ESP32)
 * @details
 *      Run: ./FW-Common/scripts/e2e_host_test.sh   (gcc, no ESP-IDF needed). Exit code 0 = every check passed.
 *      Not part of the firmware: the E2E CMakeLists.txt excludes test/.
 *      Expected values come from the spec examples (Table 6.37 and 6.38 p.96) and from the CRC32P4 check value, all
 *      re-computed with an independent script.
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "E2E_Crc.h"
#include "E2E_P04.h"
#include "E2E_SM.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define TEST_ASCII_DIGITS             "123456789"
#define TEST_ASCII_DIGITS_LEN         (9U)
#define TEST_ASCII_SPLIT_LEN          (4U)           /* First call over 4 bytes, second call over the other 5 */

#define TEST_EX_DATA_ID               (0x0A0B0C0DUL) /* Data ID of both spec examples */
#define TEST_EX_SHORT_LEN             (16U)          /* Table 6.37: header 12 + 4 user bytes, Offset 0 */
#define TEST_EX_SOMEIP_LEN            (24U)          /* Table 6.38: upper header 8 + header 12 + 4 user bytes, Offset 64 */
#define TEST_EX_SOMEIP_OFFSET_BITS    (64U)
#define TEST_GARBAGE_BYTE             (0xA5)         /* Fills a state before its Init, to catch a missing field */

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

static uint32_t s_pass_count = 0U;
static uint32_t s_fail_count = 0U;

/** @brief  Table 6.37 p.96: result of E2E_P04Protect(), Offset 0, Length 16, Counter 0 */
static const uint8_t s_ex_short[TEST_EX_SHORT_LEN] = {
    0x00U, 0x10U, 0x00U, 0x00U, 0x0AU, 0x0BU, 0x0CU, 0x0DU, /* Length | Counter | Data ID */
    0x86U, 0x2BU, 0x05U, 0x56U, 0x00U, 0x00U, 0x00U, 0x00U, /* CRC | 4 user bytes */
};

/** @brief  Table 6.38 p.96: result of E2E_P04Protect(), Offset 64 (SOME/IP use case), Length 24, Counter 0 */
static const uint8_t s_ex_someip[TEST_EX_SOMEIP_LEN] = {
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, /* Upper header: Client ID .. Return Code */
    0x00U, 0x18U, 0x00U, 0x00U, 0x0AU, 0x0BU, 0x0CU, 0x0DU, /* Length | Counter | Data ID */
    0x69U, 0xD7U, 0x50U, 0x2EU, 0x00U, 0x00U, 0x00U, 0x00U, /* CRC | 4 user bytes */
};

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Count and print one check
 *  @param   is_ok  Result of the check
 *  @param   p_name What was checked */
static void prv_expect(IN bool is_ok, IN char *p_name) {
    /* One line per check */
    if (is_ok) {
        ++s_pass_count;
        (void)printf("  [PASS] %s\n", p_name);
    } else {
        ++s_fail_count;
        (void)printf("  [FAIL] %s\n", p_name);
    }
}

/** @brief   Compare two byte arrays and print both on a mismatch
 *  @param   p_got      Produced bytes
 *  @param   p_expected Expected bytes
 *  @param   len        Number of bytes
 *  @param   p_name     What was checked */
static void prv_expect_bytes(IN uint8_t *p_got, IN uint8_t *p_expected, IN uint32_t len, IN char *p_name) {
    bool is_same = (0 == memcmp(p_got, p_expected, len));

   prv_expect(is_same, p_name);

    /* Show both arrays so the wrong field is easy to find */
    if (!is_same) {
        (void)printf("         got     :");
        for (uint32_t idx = 0U; idx < len; ++idx) {
            (void)printf(" %02X", p_got[idx]);
        }
        (void)printf("\n         expected:");
        for (uint32_t idx = 0U; idx < len; ++idx) {
            (void)printf(" %02X", p_expected[idx]);
        }
        (void)printf("\n");
    }
}

/** @brief  CRC32P4: check value, and the same CRC computed in two calls */
static void prv_test_crc(void) {
    const uint8_t *p_digits = (const uint8_t *)TEST_ASCII_DIGITS;
    uint32_t crc_one_call = E2E_Crc32P4(p_digits, TEST_ASCII_DIGITS_LEN, 0U, true);
    uint32_t crc_part = E2E_Crc32P4(p_digits, TEST_ASCII_SPLIT_LEN, 0U, true);
    uint32_t crc_two_calls = E2E_Crc32P4(&p_digits[TEST_ASCII_SPLIT_LEN], TEST_ASCII_DIGITS_LEN - TEST_ASCII_SPLIT_LEN, crc_part,
                                         false);

    (void)printf("CRC32P4\n");
    (void)printf("  one call = 0x%08lX, two calls = 0x%08lX\n", (unsigned long)crc_one_call, (unsigned long)crc_two_calls);
   prv_expect(E2E_CRC32P4_CHECK_VALUE == crc_one_call, "\"123456789\" gives the check value 0x1697D06A");
   prv_expect(crc_one_call == crc_two_calls, "4 bytes + 5 bytes in two calls give the same CRC as one call");
}

/** @brief  E2E_P04Protect() against the two spec examples */
static void prv_test_p04_protect(void) {
    e2e_p04_config_t cfg = {
        .data_id              = TEST_EX_DATA_ID,
        .offset_bits          = 0U,
        .min_data_length_bits = E2E_P04_HEADER_BITS,
        .max_data_length_bits = E2E_P04_MAX_DATA_LENGTH_BITS,
        .max_delta_counter    = 1U,
    };
    e2e_p04_protect_state_t state;
    uint8_t msg[TEST_EX_SOMEIP_LEN] = {0U};
    e2e_result_t res = E2E_E_INTERR;

    (void)printf("E2E_P04Protect\n");

    /* Table 6.37: header at byte 0. The state starts as garbage, so ProtectInit must really set it */
    (void)memset(&state, TEST_GARBAGE_BYTE, sizeof(state));
    res = E2E_P04ProtectInit(&state);
   prv_expect(E2E_E_OK == res, "ProtectInit returns E2E_E_OK");
    (void)memset(msg, 0, sizeof(msg));
    res = E2E_P04Protect(&cfg, &state, msg, TEST_EX_SHORT_LEN);
   prv_expect      (E2E_E_OK == res, "Table 6.37: Protect returns E2E_E_OK");
   prv_expect_bytes(msg, s_ex_short, TEST_EX_SHORT_LEN, "Table 6.37: bytes match the spec");
   prv_expect      (1U == state.counter, "Table 6.37: counter is 1 after the first Protect");

    /* Table 6.38: header after the 8 byte upper SOME/IP header */
    cfg.offset_bits = TEST_EX_SOMEIP_OFFSET_BITS;
    (void)memset(&state, TEST_GARBAGE_BYTE, sizeof(state));
    (void)E2E_P04ProtectInit(&state);
    (void)memset(msg, 0, sizeof(msg));
    res = E2E_P04Protect(&cfg, &state, msg, TEST_EX_SOMEIP_LEN);
   prv_expect      (E2E_E_OK == res, "Table 6.38: Protect returns E2E_E_OK");
   prv_expect_bytes(msg, s_ex_someip, TEST_EX_SOMEIP_LEN, "Table 6.38: bytes match the spec");

    /* A missing pointer is rejected */
    res = E2E_P04Protect(&cfg, NULL, msg, TEST_EX_SHORT_LEN);
   prv_expect(E2E_E_INPUTERR_NULL == res, "NULL state is rejected");

    res = E2E_P04Protect(&cfg, &state, NULL, TEST_EX_SHORT_LEN);
   prv_expect(E2E_E_INPUTERR_NULL == res, "NULL data is rejected");

    /* 10 bytes cannot hold the 12 byte header */
    res = E2E_P04Protect(&cfg, &state, msg, 10U);
   prv_expect(E2E_E_INPUTERR_WRONG == res, "Too short length is rejected");

    /* Boundary: MaxDataLength itself is still a valid length (16 bytes) */
    cfg.offset_bits = 0U;
    cfg.max_data_length_bits = 128U;
    res = E2E_P04Protect(&cfg, &state, msg, TEST_EX_SHORT_LEN);
   prv_expect(E2E_E_OK == res, "Length equal to max is accepted");

    /* The message carries the old counter, the state already holds the next one [PRS_E2E_00478] p.80 */
    state.counter = 0xFFFFU;
    res = E2E_P04Protect(&cfg, &state, msg, TEST_EX_SHORT_LEN);
   prv_expect(E2E_E_OK == res, "Counter 0xFFFF is accepted");
   prv_expect((0xFF == msg[2]) && (0xFF == msg[3]), "Counter 0xFFFF is written into the header");
   prv_expect(0 == state.counter, "Counter wraps from 0xFFFF to 0");

    /* Header only: no data behind it, so the CRC needs a single call */
    res = E2E_P04Protect(&cfg, &state, msg, 12U);
   prv_expect(E2E_E_OK == res, "Header only message is accepted");

    /* One byte more than MaxDataLength */
    res = E2E_P04Protect(&cfg, &state, msg, 17U);
   prv_expect(E2E_E_INPUTERR_WRONG == res, "Too long length is rejected");

    /* A missing configuration is rejected */
    res = E2E_P04Protect(NULL, &state, msg, TEST_EX_SHORT_LEN);
   prv_expect(E2E_E_INPUTERR_NULL == res, "NULL config is rejected");

    /* A missing state is rejected */
    res = E2E_P04ProtectInit(NULL);
   prv_expect(E2E_E_INPUTERR_NULL == res, "ProtectInit rejects a NULL state");
}

/** @brief  E2E_P04Check(): every status */
static void prv_test_p04_check(void) {
    e2e_p04_config_t cfg = {
        .data_id              = TEST_EX_DATA_ID,
        .offset_bits          = 0U,
        .min_data_length_bits = E2E_P04_HEADER_BITS,
        .max_data_length_bits = E2E_P04_MAX_DATA_LENGTH_BITS,
        .max_delta_counter    = 3U,
    };
    e2e_p04_check_state_t state = {0};
    e2e_result_t res = E2E_E_INTERR;

    (void)printf("E2E_P04Check\n");

    /* A message and its length */
    res = E2E_P04Check(&cfg, &state, s_ex_short, TEST_EX_SHORT_LEN);
   prv_expect(E2E_E_OK == res, "Check accepts a message");

    /* No new message in this cycle */
    res = E2E_P04Check(&cfg, &state, NULL, 0U);
   prv_expect(E2E_E_OK == res, "Check accepts no new data");

    /* Data and length disagree */
    res = E2E_P04Check(&cfg, &state, NULL, TEST_EX_SHORT_LEN);
   prv_expect(E2E_E_INPUTERR_WRONG == res, "Check rejects NULL data with a length");

    res = E2E_P04Check(&cfg, &state, s_ex_short, 0U);
   prv_expect(E2E_E_INPUTERR_WRONG == res, "Check rejects data with length 0");

    /* One data bit flipped on the way: the call succeeds, the message is bad */
    uint8_t msg[TEST_EX_SHORT_LEN];
    (void)memcpy(msg, s_ex_short, sizeof(msg));
    msg[15] ^= 0x01U;
    res = E2E_P04Check(&cfg, &state, msg, sizeof(msg));
   prv_expect(E2E_E_OK == res, "Corrupted message: the call itself succeeds");
   prv_expect(E2E_P04STATUS_ERROR == state.status, "Corrupted message: status is ERROR");

    /* Good messages: only the counter differs. The last accepted counter is 7 */
    e2e_p04_protect_state_t tx = {0};

    state.counter = 7U;
    tx.counter = 8U;
    (void)E2E_P04Protect(&cfg, &tx, msg, sizeof(msg));
    (void)E2E_P04Check(&cfg, &state, msg, sizeof(msg));
   prv_expect(E2E_P04STATUS_OK == state.status, "Counter + 1 is OK");

    state.counter = 7U;
    tx.counter = 7U;
    (void)E2E_P04Protect(&cfg, &tx, msg, sizeof(msg));
    (void)E2E_P04Check(&cfg, &state, msg, sizeof(msg));
   prv_expect(E2E_P04STATUS_REPEATED == state.status, "Same counter is REPEATED");

    state.counter = 7U;
    tx.counter = 10U;
    (void)E2E_P04Protect(&cfg, &tx, msg, sizeof(msg));
    (void)E2E_P04Check(&cfg, &state, msg, sizeof(msg));
   prv_expect(E2E_P04STATUS_OKSOMELOST == state.status, "Counter +3 is OKSOMELOST");

    state.counter = 7U;
    tx.counter = 50U;
    (void)E2E_P04Protect(&cfg, &tx, msg, sizeof(msg));
    (void)E2E_P04Check(&cfg, &state, msg, sizeof(msg));
   prv_expect(E2E_P04STATUS_WRONGSEQUENCE == state.status, "Counter +43 is WRONGSEQUENCE");

    /* Both sides just started: the first message is OK */
    res = E2E_P04CheckInit(&state);
   prv_expect(E2E_E_OK == res, "CheckInit returns E2E_E_OK");
    (void)E2E_P04ProtectInit(&tx);
    (void)E2E_P04Protect(&cfg, &tx, msg, sizeof(msg));
    (void)E2E_P04Check(&cfg, &state, msg, sizeof(msg));
   prv_expect(E2E_P04STATUS_OK == state.status, "First message after init is OK");

    res = E2E_P04CheckInit(NULL);
   prv_expect(E2E_E_INPUTERR_NULL == res, "CheckInit rejects a NULL state");

    /* Masquerading: a good message, but not the one this receiver expects */
    (void)E2E_P04CheckInit(&state);
    (void)E2E_P04ProtectInit(&tx);
    (void)E2E_P04Protect(&cfg, &tx, msg, sizeof(msg));
    cfg.data_id = TEST_EX_DATA_ID + 1U;
    (void)E2E_P04Check(&cfg, &state, msg, sizeof(msg));
   prv_expect(E2E_P04STATUS_ERROR == state.status, "Wrong Data ID is ERROR");
    cfg.data_id = TEST_EX_DATA_ID;

    /* A missing configuration or state is rejected */
    res = E2E_P04Check(NULL, &state, msg, sizeof(msg));
   prv_expect(E2E_E_INPUTERR_NULL == res, "Check rejects a NULL config");

    res = E2E_P04Check(&cfg, NULL, msg, sizeof(msg));
   prv_expect(E2E_E_INPUTERR_NULL == res, "Check rejects a NULL state");

    /* 10 bytes cannot hold the header, 4097 bytes is one more than MaxDataLength. Both are rejected before msg is read */
    res = E2E_P04Check(&cfg, &state, msg, 10U);
   prv_expect(E2E_E_INPUTERR_WRONG == res, "Check rejects a too short length");

    res = E2E_P04Check(&cfg, &state, msg, 4097U);
   prv_expect(E2E_E_INPUTERR_WRONG == res, "Check rejects a too long length");

    /* Wrong Length field with a matching CRC, so only the Length check can catch it */
    (void)E2E_P04CheckInit(&state);
    (void)E2E_P04ProtectInit(&tx);
    (void)E2E_P04Protect(&cfg, &tx, msg, sizeof(msg));
    msg[1] = 20U;

    uint32_t crc = E2E_Crc32P4(msg, 8U, 0U, true);
    crc = E2E_Crc32P4(&msg[12U], 4U, crc, false);
    msg[8] = (uint8_t)(crc >> 24U);
    msg[9] = (uint8_t)(crc >> 16U);
    msg[10] = (uint8_t)(crc >> 8U);
    msg[11] = (uint8_t)crc;

    (void)E2E_P04Check(&cfg, &state, msg, sizeof(msg));
   prv_expect(E2E_P04STATUS_ERROR == state.status, "Wrong Length field is ERROR");
}

/** @brief  Profile 4 status mapping, Table 6.144 p.285 */
static void prv_test_p04_map(void) {
    (void)printf("E2E_P04MapStatusToSM\n");

   prv_expect(E2E_P_OK == E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_OK), "OK maps to OK");
   prv_expect(E2E_P_OK == E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_OKSOMELOST), "OKSOMELOST maps to OK");
   prv_expect(E2E_P_ERROR == E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_ERROR), "ERROR maps to ERROR");
   prv_expect(E2E_P_REPEATED == E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_REPEATED), "REPEATED maps to REPEATED");
   prv_expect(E2E_P_NONEWDATA == E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_NONEWDATA), "NONEWDATA maps to NONEWDATA");
   prv_expect(E2E_P_WRONGSEQUENCE == E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_WRONGSEQUENCE),
               "WRONGSEQUENCE maps to WRONGSEQUENCE");

    /* The status is a leftover OK in both cases, only the return value tells that the check did not run */
   prv_expect(E2E_P_ERROR == E2E_P04MapStatusToSM(E2E_E_INPUTERR_WRONG, E2E_P04STATUS_OK), "Failed call maps to ERROR");
   prv_expect(E2E_P_ERROR == E2E_P04MapStatusToSM(E2E_E_INPUTERR_NULL, E2E_P04STATUS_OK), "NULL input maps to ERROR");

   prv_expect(E2E_P_ERROR == E2E_P04MapStatusToSM(E2E_E_OK, (e2e_p04_check_status_t)99), "Unknown status maps to ERROR");
}

/** @brief  E2E state machine: replay a sequence of statuses */
static void prv_test_sm(void) {
    (void)printf("E2E_SMCheck\n");

    /** @todo    [User] Replay the 10-step table of section 8.5 in document/E2E_Theory_Summary.md: one configuration, a list
     *           of input statuses, and the expected sm_state after each step. Then add your own: a sender that hangs (only
     *           REPEATED), and a configuration that E2E_SMCheckInit() must reject. */
}

/* FUNCTION IMPLEMENTATIONS ******************************************************************************************************
 ********************************************************************************************************************************/

int main(void) {
   prv_test_crc        ();
   prv_test_p04_protect();
   prv_test_p04_check  ();
   prv_test_p04_map    ();
   prv_test_sm         ();

    (void)printf("\n%lu passed, %lu failed\n", (unsigned long)s_pass_count, (unsigned long)s_fail_count);

    /* Exit code for scripts and CI */
    return (0U == s_fail_count) ? 0 : 1;
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/