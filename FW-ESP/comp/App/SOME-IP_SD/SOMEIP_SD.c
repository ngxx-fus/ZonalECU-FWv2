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

static bool prv_is_table_valid(IN void *p_table, IN uint16_t len) {
    /* A table may be NULL only when it has no entries */
    return (NULL != p_table) || (0U == len);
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



/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/
