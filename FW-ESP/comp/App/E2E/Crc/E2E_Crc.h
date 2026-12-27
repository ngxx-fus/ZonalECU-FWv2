/********************************************************************************************************************************
 * @file E2E_Crc.h
 * @ingroup ZonalECU_FWv2
 * @brief CRC routines used by the E2E profiles
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __E2E_CRC_H__
#define __E2E_CRC_H__

/** @brief   CRC32P4: the CRC of E2E Profile 4                                     [PRS_E2E_00329] [PRS_E2E_00330] p.81
 *  @note    Same behavior as Crc_CalculateCRC32P4() of SWS_CRCLibrary, which the PRS refers to (p.79, p.97).
 *           It is NOT the Ethernet CRC-32 (polynomial 0x04C11DB7): the polynomial is 0xF4ACFB13. */

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include <stdbool.h>
#include <stdint.h>
#include "Macros.h"

/* HEADERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

HEADER_CPP

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief  Parameters of CRC32P4. Polynomial from p.79, the others from SWS_CRCLibrary (re-checked against Table 6.37 / 6.38) */
#define E2E_CRC32P4_POLY              (0xF4ACFB13UL) /*!< Normal form, as written in the PRS */
#define E2E_CRC32P4_POLY_REFLECTED    (0xC8DF352FUL) /*!< Same polynomial, bits reversed: for an LSB-first loop */
#define E2E_CRC32P4_START_VALUE       (0xFFFFFFFFUL) /*!< Start value of the first call */
#define E2E_CRC32P4_XOR_VALUE         (0xFFFFFFFFUL) /*!< Final XOR */
#define E2E_CRC32P4_CHECK_VALUE       (0x1697D06AUL) /*!< CRC32P4 of the 9 ASCII bytes "123456789" */

/* SHARED FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Compute CRC32P4 over a block of bytes, possibly in several calls
 *  @details One call: is_first_call = true. Several blocks (Profile 4 skips its own CRC field, Figure 6.34 p.85):
 *           first block with is_first_call = true, next blocks with is_first_call = false and start_value = the result
 *           of the previous call.
 *  @param   p_data        First byte of the block
 *  @param   length        Number of bytes in the block
 *  @param   start_value   Ignored when is_first_call is true. Otherwise the value returned by the previous call
 *  @param   is_first_call true for the first block
 *  @return  CRC after this block (already XORed, so it can be written to the header directly) */
uint32_t E2E_Crc32P4(IN uint8_t *p_data, IN uint32_t length, IN uint32_t start_value, IN bool is_first_call);

/* FOOTERS ***********************************************************************************************************************
 ********************************************************************************************************************************/

FOOTER_CPP

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __E2E_CRC_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/