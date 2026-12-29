/********************************************************************************************************************************
 * @file E2E_P04.c
 * @ingroup ZonalECU_FWv2
 * @brief E2E Profile 4: Protect, Check and status mapping
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stddef.h>
#include <stdint.h>
#include "E2E_Crc.h"
#include "E2E_P04.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief  Bit shift that moves a byte to position 1..3 of a uint32 */
#define E2E_P04_SHIFT_BYTE1    (8U)
#define E2E_P04_SHIFT_BYTE2    (16U)
#define E2E_P04_SHIFT_BYTE3    (24U)

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

/* Big-endian access, byte by byte so any alignment works. Profile 4 is always big-endian (p.80). Kept here and not taken
 * from SOME-IP, so that E2E does not depend on SOME-IP. */

static inline uint16_t prv_read_u16_be(IN uint8_t *p_src) {
    /* Most significant byte first */
    return (uint16_t)(((uint16_t)p_src[0] << E2E_P04_SHIFT_BYTE1) | (uint16_t)p_src[1]);
}

static inline uint32_t prv_read_u32_be(IN uint8_t *p_src) {
    /* Most significant byte first */
    return ((uint32_t)p_src[0] << E2E_P04_SHIFT_BYTE3) | ((uint32_t)p_src[1] << E2E_P04_SHIFT_BYTE2) |
           ((uint32_t)p_src[2] << E2E_P04_SHIFT_BYTE1) | ((uint32_t)p_src[3]);
}

static inline void prv_write_u16_be(OUT uint8_t *p_dst, IN uint16_t value) {
    p_dst[0] = (uint8_t)(value >> E2E_P04_SHIFT_BYTE1);
    p_dst[1] = (uint8_t)(value);
}

static inline void prv_write_u32_be(OUT uint8_t *p_dst, IN uint32_t value) {
    p_dst[0] = (uint8_t)(value >> E2E_P04_SHIFT_BYTE3);
    p_dst[1] = (uint8_t)(value >> E2E_P04_SHIFT_BYTE2);
    p_dst[2] = (uint8_t)(value >> E2E_P04_SHIFT_BYTE1);
    p_dst[3] = (uint8_t)(value);
}

/** @brief  CRC over all of Data[] except the CRC field itself                          [PRS_E2E_00367] Figure 6.34 p.85 */
static uint32_t prv_compute_crc(IN uint8_t *p_data, IN uint16_t length, IN uint32_t offset) {
    uint32_t tail_start = offset + E2E_P04_HEADER_SIZE;

    /* First part: from the start of Data[] up to the CRC field */
    uint32_t crc = E2E_Crc32P4(p_data, offset + E2E_P04_OFS_CRC, 0U, true);

    /* Second part: only when data follows the header. Compared, not subtracted: an unsigned difference would wrap */
    if (length > tail_start) {
        crc = E2E_Crc32P4(&p_data[tail_start], length - tail_start, crc, false);
    }

    return crc;
}

/* FUNCTION IMPLEMENTATIONS ******************************************************************************************************
 ********************************************************************************************************************************/

e2e_result_t E2E_P04ProtectInit(OUT e2e_p04_protect_state_t *p_state) {
    if (p_state == NULL) {
        return E2E_E_INPUTERR_NULL;
    }

    p_state->counter = 0;

    return E2E_E_OK;
}

e2e_result_t E2E_P04Protect(IN e2e_p04_config_t *p_config, INOUT e2e_p04_protect_state_t *p_state, INOUT uint8_t *p_data,
                            IN uint16_t length) {
    uint32_t offset = 0U;
    uint32_t crc = 0U;

    /* Step 1: verify inputs, before any byte is written (Figure 6.29 p.83). Pointers first: the limits are read from p_config */
    if (NULL == p_config || NULL == p_state || NULL == p_data) {
        return E2E_E_INPUTERR_NULL;
    }

    /* The limits are configured in bits, length is in bytes. Both limits are still valid lengths */
    if ((length < (p_config->min_data_length_bits / E2E_P04_BITS_PER_BYTE)) ||
        (length > (p_config->max_data_length_bits / E2E_P04_BITS_PER_BYTE))) {
        return E2E_E_INPUTERR_WRONG;
    }

    /* Step 2: position of the header, in bytes (Figure 6.30 p.83) */
    offset = p_config->offset_bits / E2E_P04_BITS_PER_BYTE;

    /* Step 3: write Length, Counter and Data ID. They come before the CRC because the CRC covers them [PRS_E2E_00330] p.81 */
   prv_write_u16_be(&p_data[offset + E2E_P04_OFS_LENGTH], length);
   prv_write_u16_be(&p_data[offset + E2E_P04_OFS_COUNTER], p_state->counter);
   prv_write_u32_be(&p_data[offset + E2E_P04_OFS_DATA_ID], p_config->data_id);

    /* Step 4: CRC over all of Data[] except the CRC field itself (Figure 6.34 p.85) */
    crc = prv_compute_crc(p_data, length, offset);

    /* Step 5: write the CRC into the header */
   prv_write_u32_be(&p_data[offset + E2E_P04_OFS_CRC], crc);

    /* Step 6: counter for the next message. uint16_t wraps from 0xFFFF to 0 by itself [PRS_E2E_00478] p.80 */
    p_state->counter++;

    return E2E_E_OK;
}

e2e_result_t E2E_P04CheckInit(OUT e2e_p04_check_state_t *p_state) {
    if (p_state == NULL) {
        return E2E_E_INPUTERR_NULL;
    }

    /* The sender starts at 0, so its first message gives a delta of 1 */
    p_state->counter = 0xFFFFU;

    /* Nothing was received yet */
    p_state->status = E2E_P04STATUS_NONEWDATA;

    return E2E_E_OK;
}

e2e_result_t E2E_P04Check(IN e2e_p04_config_t *p_config, INOUT e2e_p04_check_state_t *p_state, IN uint8_t *p_data,
                          IN uint16_t length) {
    uint32_t offset = 0U;
    uint16_t received_length = 0U;
    uint16_t received_counter = 0U;
    uint32_t received_data_id = 0U;
    uint32_t received_crc = 0U;
    uint32_t computed_crc = 0U;
    uint16_t delta_counter = 0U;

    /* Step 1: verify inputs (Figure 6.42 p.91). A NULL p_data is not an error here, see below */
    if (NULL == p_config || NULL == p_state) {
        return E2E_E_INPUTERR_NULL;
    }

    /* No data means length 0, data means a length: anything else is a wrong call */
    if ((NULL == p_data && length != 0U) || (NULL != p_data && length == 0U)) {
        return E2E_E_INPUTERR_WRONG;
    }

    /* No new message in this cycle: there is nothing to read, so skip steps 2..5 (Figure 6.41 p.90) */
    if (NULL == p_data) {
        p_state->status = E2E_P04STATUS_NONEWDATA;
        return E2E_E_OK;
    }

    /* The limits are configured in bits, length is in bytes. Both limits are still valid lengths */
    if ((length < (p_config->min_data_length_bits / E2E_P04_BITS_PER_BYTE)) ||
        (length > (p_config->max_data_length_bits / E2E_P04_BITS_PER_BYTE))) {
        return E2E_E_INPUTERR_WRONG;
    }

    /* Step 2: position of the header, in bytes */
    offset = p_config->offset_bits / E2E_P04_BITS_PER_BYTE;

    /* Step 3: read the four header fields (Figures 6.43 .. 6.46 p.91-92) */
    received_length = prv_read_u16_be(&p_data[offset + E2E_P04_OFS_LENGTH]);
    received_counter = prv_read_u16_be(&p_data[offset + E2E_P04_OFS_COUNTER]);
    received_data_id = prv_read_u32_be(&p_data[offset + E2E_P04_OFS_DATA_ID]);
    received_crc = prv_read_u32_be(&p_data[offset + E2E_P04_OFS_CRC]);

    /* Step 4: compute the CRC again over the received bytes */
    computed_crc = prv_compute_crc(p_data, length, offset);

    /* Step 5: do checks (Figure 6.47 p.93). CRC first: before it matches, no field of the message can be trusted. The state
     * counter is kept, because the received counter may be the damaged part */
    if ((received_crc != computed_crc) || (received_data_id != p_config->data_id) || (received_length != length)) {
        p_state->status = E2E_P04STATUS_ERROR;
        return E2E_E_OK;
    }

    /* The cast to the counter type makes the difference wrap: 0x0001 - 0xFFFE = 3 */
    delta_counter = (uint16_t)(received_counter - p_state->counter);

    /* The message itself is good, the counter tells whether messages were lost or repeated */
    if (delta_counter > p_config->max_delta_counter) {
        p_state->status = E2E_P04STATUS_WRONGSEQUENCE;
    } else if (delta_counter == 0U) {
        p_state->status = E2E_P04STATUS_REPEATED;
    } else if (delta_counter == 1U) {
        p_state->status = E2E_P04STATUS_OK;
    } else {
        p_state->status = E2E_P04STATUS_OKSOMELOST;
    }

    /* Also after WRONGSEQUENCE, so the next message is compared with this one */
    p_state->counter = received_counter;

    return E2E_E_OK;
}

e2e_p_check_status_t E2E_P04MapStatusToSM(IN e2e_result_t check_return, IN e2e_p04_check_status_t status) {
    /* The check did not run, so status is left over from an earlier call. Not in Table 6.144: fail-safe design choice */
    if (E2E_E_OK != check_return) {
        return E2E_P_ERROR;
    }

    /* Table 6.144 p.285 [PRS_E2E_00600]. No cast: both enums use different numbers for the same name */
    switch (status) {
        case E2E_P04STATUS_OK:
        case E2E_P04STATUS_OKSOMELOST:
            return E2E_P_OK;
        case E2E_P04STATUS_REPEATED:
            return E2E_P_REPEATED;
        case E2E_P04STATUS_NONEWDATA:
            return E2E_P_NONEWDATA;
        case E2E_P04STATUS_WRONGSEQUENCE:
            return E2E_P_WRONGSEQUENCE;
        case E2E_P04STATUS_ERROR:
        default: /* Unknown value: fail-safe */
            return E2E_P_ERROR;
    }
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/