/********************************************************************************************************************************
 * @file CAN_Drv.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief Bare-metal bxCAN (CAN1) driver implementation for STM32F103C8T6.
 ********************************************************************************************************************************/

#include "CAN_Drv.h"

#define REG32(addr)         (*(volatile uint32_t *)(addr))

#define RCC_APB2ENR         REG32(0x40021018UL)
#define RCC_APB1ENR         REG32(0x4002101CUL)
#define AFIO_MAPR           REG32(0x40010004UL)
#define GPIOB_CRH           REG32(0x40010C04UL)
#define GPIOB_ODR           REG32(0x40010C0CUL)

#define CAN1_BASE_ADDR      (0x40006400UL)
#define CAN1_MCR            REG32(CAN1_BASE_ADDR + 0x000UL)
#define CAN1_MSR            REG32(CAN1_BASE_ADDR + 0x004UL)
#define CAN1_TSR            REG32(CAN1_BASE_ADDR + 0x008UL)
#define CAN1_RF0R           REG32(CAN1_BASE_ADDR + 0x00CUL)
#define CAN1_BTR            REG32(CAN1_BASE_ADDR + 0x01CUL)

#define CAN1_TI0R           REG32(CAN1_BASE_ADDR + 0x180UL)
#define CAN1_TDT0R          REG32(CAN1_BASE_ADDR + 0x184UL)
#define CAN1_TDL0R          REG32(CAN1_BASE_ADDR + 0x188UL)
#define CAN1_TDH0R          REG32(CAN1_BASE_ADDR + 0x18CUL)

#define CAN1_RI0R           REG32(CAN1_BASE_ADDR + 0x1B0UL)
#define CAN1_RDT0R          REG32(CAN1_BASE_ADDR + 0x1B4UL)
#define CAN1_RDL0R          REG32(CAN1_BASE_ADDR + 0x1B8UL)
#define CAN1_RDH0R          REG32(CAN1_BASE_ADDR + 0x1BCUL)

#define CAN1_FMR            REG32(CAN1_BASE_ADDR + 0x200UL)
#define CAN1_FM1R           REG32(CAN1_BASE_ADDR + 0x204UL)
#define CAN1_FS1R           REG32(CAN1_BASE_ADDR + 0x20CUL)
#define CAN1_FA1R           REG32(CAN1_BASE_ADDR + 0x21CUL)
#define CAN1_F0R1           REG32(CAN1_BASE_ADDR + 0x240UL)
#define CAN1_F0R2           REG32(CAN1_BASE_ADDR + 0x244UL)

#define CAN_INIT_TIMEOUT    (100000UL)

extern uint32_t g_stm_apb1_hz;

ze_err_t ZE_CAN_Open(void) {
    uint32_t timeout = CAN_INIT_TIMEOUT;

    /* Enable AFIO (bit 0), GPIOB (bit 3) on APB2 and CAN1 (bit 25) on APB1 */
    RCC_APB2ENR |= (1UL << 0) | (1UL << 3);
    RCC_APB1ENR |= (1UL << 25);

    /* Remap CAN1 to PB8 (RX) / PB9 (TX): AFIO_MAPR[14:13] = 10 */
    AFIO_MAPR = (AFIO_MAPR & ~(0x3UL << 13)) | (0x2UL << 13);

    /* PB8 (CAN_RX): Input pull-up (0x8) CRH[3:0], PB9 (CAN_TX): AF PP 50MHz (0xB) CRH[7:4] */
    GPIOB_CRH = (GPIOB_CRH & ~0x000000FFUL) | 0x000000B8UL;
    GPIOB_ODR |= (1UL << 8); /* Pull-up on PB8 */

    /* Enter bxCAN initialization mode (INRQ = 1, SLEEP = 0) */
    CAN1_MCR = (CAN1_MCR & ~(1UL << 1)) | (1UL << 0);
    while ((0UL == (CAN1_MSR & (1UL << 0))) && (timeout > 0UL)) {
        timeout--;
    }
    if (0UL == timeout) {
        return ZE_ERR_TIMEOUT;
    }

    /* Enable ABOM (auto bus-off recovery, bit 6) */
    CAN1_MCR |= (1UL << 6);

    /* Bit timing for 500 kbps: 16 TQ for 8 MHz HSI fallback, 18 TQ for 36 MHz APB1 */
    if (8000000UL == g_stm_apb1_hz) {
        /* 8 MHz / (1 * (1 + 13 + 2)) = 500 kbps */
        CAN1_BTR = (12UL << 16) | (1UL << 20);
    } else {
        uint32_t brp = (g_stm_apb1_hz / (500000UL * 18UL));
        if (0UL == brp) {
            brp = 1UL;
        }
        /* SJW=0 (1 TQ), TS1=14 (15 TQ), TS2=1 (2 TQ) -> 1+15+2 = 18 TQ */
        CAN1_BTR = ((brp - 1UL) & 0x3FFUL) | (14UL << 16) | (1UL << 20);
    }

    /* Leave initialization mode */
    CAN1_MCR &= ~(1UL << 0);
    timeout = CAN_INIT_TIMEOUT;
    while ((0UL != (CAN1_MSR & (1UL << 0))) && (timeout > 0UL)) {
        timeout--;
    }
    if (0UL == timeout) {
        return ZE_ERR_TIMEOUT;
    }

    /* Configure Filter Bank 0: 32-bit mask mode, accept all frames -> FIFO 0 */
    CAN1_FMR |= (1UL << 0); /* FINIT = 1 */
    CAN1_FA1R &= ~(1UL << 0);
    CAN1_FS1R |= (1UL << 0);  /* 32-bit scale */
    CAN1_FM1R &= ~(1UL << 0); /* Mask mode */
    CAN1_F0R1 = 0x00000000UL;
    CAN1_F0R2 = 0x00000000UL;
    CAN1_FA1R |= (1UL << 0); /* Activate filter 0 */
    CAN1_FMR &= ~(1UL << 0); /* FINIT = 0 */

    return ZE_SUCCESS;
}

ze_err_t ZE_CAN_FrameSend(IN const ze_can_frame_t *p_frame) {
    uint32_t tir = 0UL;
    uint32_t timeout = CAN_INIT_TIMEOUT;

    if ((NULL == p_frame) || (p_frame->dlc > ZE_CAN_CLASSIC_MAX_DLC)) {
        return ZE_ERR_INVALID_ARG;
    }

    /* Wait for Mailbox 0 empty (TME0 = bit 26) */
    while ((0UL == (CAN1_TSR & (1UL << 26))) && (timeout > 0UL)) {
        timeout--;
    }
    if (0UL == timeout) {
        return ZE_ERR_TIMEOUT;
    }

    if (ZE_CAN_ID_EXT == p_frame->id_format) {
        if (p_frame->identifier > ZE_CAN_EXT_ID_MASK) {
            return ZE_ERR_INVALID_ARG;
        }
        tir = ((p_frame->identifier & ZE_CAN_EXT_ID_MASK) << 3) | (1UL << 2); /* IDE = 1 */
    } else {
        if (p_frame->identifier > ZE_CAN_STD_ID_MASK) {
            return ZE_ERR_INVALID_ARG;
        }
        tir = ((p_frame->identifier & ZE_CAN_STD_ID_MASK) << 21);
    }

    if (ZE_CAN_FRAME_REMOTE == p_frame->frame_type) {
        tir |= (1UL << 1); /* RTR = 1 */
    }

    CAN1_TDT0R = (uint32_t)(p_frame->dlc & 0x0FU);
    CAN1_TDL0R = p_frame->data.u32[0];
    CAN1_TDH0R = p_frame->data.u32[1];
    CAN1_TI0R = tir | (1UL << 0); /* TXRQ = 1 */

    return ZE_SUCCESS;
}

ze_err_t ZE_CAN_FrameReceive(OUT ze_can_frame_t *p_frame) {
    uint32_t rir;

    if (NULL == p_frame) {
        return ZE_ERR_INVALID_ARG;
    }

    if (0UL == (CAN1_RF0R & 0x03UL)) {
        return ZE_ERR_NOT_FOUND;
    }

    rir = CAN1_RI0R;
    if (0UL != (rir & (1UL << 2))) {
        p_frame->id_format = ZE_CAN_ID_EXT;
        p_frame->identifier = (rir >> 3) & ZE_CAN_EXT_ID_MASK;
    } else {
        p_frame->id_format = ZE_CAN_ID_STD;
        p_frame->identifier = (rir >> 21) & ZE_CAN_STD_ID_MASK;
    }

    p_frame->frame_type = (0UL != (rir & (1UL << 1))) ? ZE_CAN_FRAME_REMOTE : ZE_CAN_FRAME_DATA;
    p_frame->dlc = (uint8_t)(CAN1_RDT0R & 0x0FU);
    if (p_frame->dlc > ZE_CAN_CLASSIC_MAX_DLC) {
        p_frame->dlc = ZE_CAN_CLASSIC_MAX_DLC;
    }

    p_frame->data.u32[0] = CAN1_RDL0R;
    p_frame->data.u32[1] = CAN1_RDH0R;

    /* Release FIFO 0 output mailbox (RFOM0 = bit 5) */
    CAN1_RF0R |= (1UL << 5);

    return ZE_SUCCESS;
}