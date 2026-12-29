/********************************************************************************************************************************
 * @file E2E_P04.h
 * @ingroup ZonalECU_FWv2
 * @brief E2E Profile 4: header layout, configuration, state, Protect and Check
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __E2E_P04_H__
#define __E2E_P04_H__

/** @brief   E2E Profile 4 (chapter 6.5, p.79-96)
 *  @details 12 byte header, big-endian, anywhere in the protected bytes Data[] (Offset in bits, multiple of 8):
 *           | Length 16 | Counter 16 | Data ID 32 | CRC 32 |                                         Figure 6.26 p.80
 *           With SOME/IP, Data[] starts at the Client ID and Offset = 64 bits, so the header sits right after the
 *           Return Code and the payload starts at byte 28 of the message ([PRS_SOMEIP_00941] SOMEIP p.20, [UC_00238]
 *           E2E p.295).
 *  @note    Forward (E2E_P04Forward) is not implemented: the ZECU does not relay E2E protected messages.
 *  @see     AUTOSAR_PRS_E2EProtocol (FO R20-11) */

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include "Macros.h"
#include "E2E_Types.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

HEADER_CPP

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief  Limits of the configuration, in BITS like the configuration itself    [PRS_E2E_00651] Table 6.34 p.95 */
#define E2E_P04_HEADER_BITS             (96U)    /*!< 12 byte header: smallest MinDataLength */
#define E2E_P04_MAX_DATA_LENGTH_BITS    (32768U) /*!< 4 KiB: largest MaxDataLength */
#define E2E_P04_BITS_PER_BYTE           (8U)

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief  Byte offsets of the header fields, counted from the first header byte (Data[Offset / 8]) Figure 6.26 p.80 */
enum e_e2e_p04_header_offset {
    E2E_P04_OFS_LENGTH  = 0, /*!< 2 bytes, BE */
    E2E_P04_OFS_COUNTER = 2, /*!< 2 bytes, BE */
    E2E_P04_OFS_DATA_ID = 4, /*!< 4 bytes, BE */
    E2E_P04_OFS_CRC     = 8, /*!< 4 bytes, BE */
    E2E_P04_HEADER_SIZE = 12,
};

/** @brief   Verdict of E2E_P04Check() on the received bytes                     [PRS_E2E_00590] Table 6.33 p.94
 *  @note    Mapped to e2e_p_check_status_t by E2E_P04MapStatusToSM() [PRS_E2E_00600] Table 6.144 p.285 */
typedef enum e_e2e_p04_check_status {
    E2E_P04STATUS_OK            = 0, /*!< All checks passed, counter +1 */
    E2E_P04STATUS_NONEWDATA,         /*!< No new message: nothing was checked */
    E2E_P04STATUS_ERROR,             /*!< CRC, Data ID or Length wrong */
    E2E_P04STATUS_REPEATED,          /*!< Checks passed, counter unchanged */
    E2E_P04STATUS_OKSOMELOST,        /*!< Checks passed, counter +2 .. +MaxDeltaCounter */
    E2E_P04STATUS_WRONGSEQUENCE,     /*!< Checks passed, counter jumped more than MaxDeltaCounter */
} e2e_p04_check_status_t;

/** @brief   Configuration shared by Protect and Check of one protected message          [PRS_E2E_00651] Table 6.34 p.95
 *  @note    One configuration per event / field. Sender and receiver must use the same values. */
typedef struct st_e2e_p04_config {
    uint32_t data_id;              /*!< System-unique ID of this message, sent in the header [PRS_E2E_00326] p.80 */
    uint32_t offset_bits;          /*!< Bit offset of the header in Data[]: multiple of 8, 0 .. MaxDataLength - 96 */
    uint32_t min_data_length_bits; /*!< Shortest accepted Data[] in bits: 96 .. 32768, multiple of 8 */
    uint32_t max_data_length_bits; /*!< Longest accepted Data[] in bits: MinDataLength .. 32768, multiple of 8 */
    uint16_t max_delta_counter;    /*!< Largest accepted counter jump between two received messages */
} e2e_p04_config_t;

/** @brief  State of the sender                                                        [PRS_E2E_00649] Table 6.31 p.93 */
typedef struct st_e2e_p04_protect_state {
    uint16_t counter; /*!< Counter to write into the NEXT protected message */
} e2e_p04_protect_state_t;

/** @brief  State of the receiver                                                      [PRS_E2E_00650] Table 6.32 p.94 */
typedef struct st_e2e_p04_check_state {
    e2e_p04_check_status_t status;  /*!< Verdict of the last E2E_P04Check() call */
    uint16_t               counter; /*!< Counter of the previous accepted message */
} e2e_p04_check_state_t;

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Initialize the sender state before the first E2E_P04Protect()
 *  @param   p_state Sender state
 *  @retval  E2E_E_OK            State ready
 *  @retval  E2E_E_INPUTERR_NULL p_state is NULL */
e2e_result_t E2E_P04ProtectInit(OUT e2e_p04_protect_state_t *p_state);

/** @brief   Write the Profile 4 header into Data[] and advance the counter      [PRS_E2E_00362] Figure 6.28 p.82
 *  @note    Data[] must be final before this call: every byte except the CRC field is covered by the CRC.
 *  @param   p_config Configuration of this message
 *  @param   p_state  Sender state, its counter is advanced
 *  @param   p_data   Data[]: first protected byte (with SOME/IP: the Client ID). The header area is overwritten
 *  @param   length   Number of bytes in Data[], header included
 *  @retval  E2E_E_OK             Header written
 *  @retval  E2E_E_INPUTERR_NULL  A pointer is NULL
 *  @retval  E2E_E_INPUTERR_WRONG length outside [MinDataLength, MaxDataLength] */
e2e_result_t E2E_P04Protect(IN e2e_p04_config_t *p_config, INOUT e2e_p04_protect_state_t *p_state, INOUT uint8_t *p_data,
                            IN uint16_t length);

/** @brief   Initialize the receiver state before the first E2E_P04Check()
 *  @param   p_state Receiver state
 *  @retval  E2E_E_OK            State ready
 *  @retval  E2E_E_INPUTERR_NULL p_state is NULL */
e2e_result_t E2E_P04CheckInit(OUT e2e_p04_check_state_t *p_state);

/** @brief   Check one received Data[] and store the verdict in p_state->status    [PRS_E2E_00355] Figure 6.41 p.90
 *  @note    "No new message" is passed as p_data = NULL and length = 0: the status becomes NONEWDATA.
 *  @param   p_config Configuration of this message (same values as the sender)
 *  @param   p_state  Receiver state: status is written, counter is updated as the spec says
 *  @param   p_data   Received Data[], or NULL when nothing new was received
 *  @param   length   Number of bytes in Data[], or 0 when nothing new was received
 *  @retval  E2E_E_OK             Check done, see p_state->status (even when the CRC is wrong)
 *  @retval  E2E_E_INPUTERR_NULL  p_config or p_state is NULL
 *  @retval  E2E_E_INPUTERR_WRONG p_data and length disagree, or length outside [MinDataLength, MaxDataLength] */
e2e_result_t E2E_P04Check(IN e2e_p04_config_t *p_config, INOUT e2e_p04_check_state_t *p_state, IN uint8_t *p_data,
                          IN uint16_t length);

/** @brief   Map the result of E2E_P04Check() to the input of the state machine  [PRS_E2E_00600] Table 6.144 p.285
 *  @param   check_return Value returned by E2E_P04Check()
 *  @param   status       p_state->status after that call
 *  @return  Profile-independent status for E2E_SMCheck() */
e2e_p_check_status_t E2E_P04MapStatusToSM(IN e2e_result_t check_return, IN e2e_p04_check_status_t status);

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

FOOTER_CPP

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __E2E_P04_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/