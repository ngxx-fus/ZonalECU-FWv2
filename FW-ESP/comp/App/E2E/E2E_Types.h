/********************************************************************************************************************************
 * @file E2E_Types.h
 * @ingroup ZonalECU_FWv2
 * @brief Types shared by every part of the E2E component: return codes, profile-independent status, state machine status
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __E2E_TYPES_H__
#define __E2E_TYPES_H__

/** @brief   AUTOSAR E2E Communication Protection: common types
 *  @note    The PRS gives only the names of these values, not their numbers (the numbers are in SWS_E2ELibrary). Code
 *           must compare with the names, never with a number.
 *  @see     AUTOSAR_PRS_E2EProtocol (FO R20-11) */

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include "Macros.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

HEADER_CPP

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Return value of every E2E function (Figure 6.28, Figure 6.37 and the state machine figures)
 *  @note    This is the result of the CALL, not of the received bytes. E2E_P04Check() returns E2E_E_OK even when the CRC
 *           is wrong: the verdict on the received bytes is in State->Status. */
typedef enum e_e2e_result {
    E2E_E_OK             = 0, /*!< Function completed */
    E2E_E_INPUTERR_NULL,      /*!< A pointer argument is NULL */
    E2E_E_INPUTERR_WRONG,     /*!< An argument is out of range (length, configuration) */
    E2E_E_INTERR,             /*!< Internal error (also returned by the stubs until they are implemented) */
    E2E_E_WRONGSTATE,         /*!< State machine used before E2E_SMCheckInit() (Figure 6.244 p.278) */
} e2e_result_t;

/** @brief   Profile-independent check status: input of the state machine          [PRS_E2E_00597] Table 6.139 p.283
 *  @note    Every profile maps its own status to one of these values ([PRS_E2E_00600] Table 6.144 p.285 for Profile 4).
 *           Stored as uint8_t in the state machine window. */
typedef enum e_e2e_p_check_status {
    E2E_P_OK            = 0, /*!< Checks passed (OK or OKSOMELOST of the profile) */
    E2E_P_REPEATED,          /*!< Counter did not change */
    E2E_P_WRONGSEQUENCE,     /*!< Counter jumped more than MaxDeltaCounter */
    E2E_P_ERROR,             /*!< CRC, Data ID or Length wrong */
    E2E_P_NOTAVAILABLE,      /*!< Empty slot of the window, never returned by a profile */
    E2E_P_NONEWDATA,         /*!< No new message since the last check */
} e2e_p_check_status_t;

/** @brief   Status of the communication channel, kept by the state machine   [PRS_E2E_00596] Table 6.138 p.283
 *  @note    Only E2E_SM_VALID means the received values may be used. */
typedef enum e_e2e_sm_state {
    E2E_SM_VALID   = 0, /*!< Communication works, values can be used */
    E2E_SM_DEINIT,      /*!< E2E_SMCheckInit() not called yet */
    E2E_SM_NODATA,      /*!< Nothing usable received since init */
    E2E_SM_INIT,        /*!< Some messages received, not enough to trust the channel yet */
    E2E_SM_INVALID,     /*!< Communication does not work, values must not be used */
} e2e_sm_state_t;

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

FOOTER_CPP

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __E2E_TYPES_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/