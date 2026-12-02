/********************************************************************************************************************************
 * @file W5500.c
 * @ingroup ZonalECU_FWv2
 * @brief Source file for [[W5500 Service]]. Initializes W5500 Ethernet controller and monitors PHY link status.
 ********************************************************************************************************************************/

/* INCLUDES **********************************************************************************************************************
 ********************************************************************************************************************************/

#include "W5500.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "Comm/ESP-Logger/SysLog.h"
#include "Comm/ETH-W5500_b/All.h"

/* MACROS ************************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_W5500_MAC_ADDR_BYTES    (6U)    /*!< Ethernet MAC address length in bytes */
#define ZE_W5500_POLL_INTERVAL_MS  (1000U) /*!< PHY link status polling interval in milliseconds */
#define ZE_W5500_RETRY_DELAY_MS    (2000U) /*!< Retry delay in milliseconds if hardware init fails */
#define ZE_W5500_PHY_AUTONEG_RST   (0x78U) /*!< PHYCFGR: RST=0 (reset), OPMD=1, OPMDC=111 (All-capable Auto-Neg) */
#define ZE_W5500_PHY_AUTONEG_RUN   (0xF8U) /*!< PHYCFGR: RST=1 (normal), OPMD=1, OPMDC=111 (All-capable Auto-Neg) */
#define ZE_W5500_PHY_RESET_WAIT_MS (20U)   /*!< PHY reset pulse duration in milliseconds */

/* DEFINITIONS *******************************************************************************************************************
 ********************************************************************************************************************************/

/* PRIVATE FUNCTION PROTOTYPES ***************************************************************************************************
 ********************************************************************************************************************************/

static ze_err_t prv_w5500_hw_init   (void);
static ze_err_t prv_w5500_net_config(void);
static ze_err_t prv_w5500_net_verify(void);
static void     prv_w5500_poll_phy  (inout bool rw_ptr p_was_link_up);

/* PRIVATE VARIABLES *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief Ethernet MAC address loaded from FW-Config.h (ZE_ETH_MAC_ADDR) */
static const uint8_t s_w5500_mac[ZE_W5500_MAC_ADDR_BYTES] = ZE_ETH_MAC_ARRAY;

/* PRIVATE FUNCTIONS *************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   Open W5500 SPI driver, perform reset, and verify silicon chip version
 *  @return  ZE_SUCCESS on success, or specific error code */
static ze_err_t prv_w5500_hw_init(void) {
    ze_err_t err = ZE_SUCCESS;
    uint8_t chip_ver = 0U;

    err = ZE_W5500_Open(&g_ze_w5500_ctrl, gp_ze_w5500_config);
    if ((ZE_SUCCESS != err) && (ZE_ERR_ALREADY_OPENED != err)) {
       ZE_LOGE("W5500 Open failed (err %d)", err);
        return err;
    }

    err = ZE_W5500_HwReset(&g_ze_w5500_ctrl);
    if (ZE_ERR_NOT_SUPPORTED == err) {
        err = ZE_W5500_SwReset(&g_ze_w5500_ctrl);
    }

    if (ZE_SUCCESS != err) {
       ZE_LOGE("W5500 Reset failed (err %d)", err);
        return err;
    }

    err = ZE_W5500_VersionGet(&g_ze_w5500_ctrl, &chip_ver);
    if (ZE_SUCCESS != err) {
       ZE_LOGE("W5500 VersionGet failed (err %d)", err);
        return err;
    }

    if (ZE_W5500_CHIP_VERSION != chip_ver) {
       ZE_LOGE("W5500 unexpected VERSIONR: 0x%02X (expected 0x%02X)", (unsigned)chip_ver, (unsigned)ZE_W5500_CHIP_VERSION);
        return ZE_ERR_INVALID_RESPONSE;
    }

   ZE_LOGI("W5500 detected (VERSIONR=0x%02X)", (unsigned)chip_ver);
    return ZE_SUCCESS;
}

/** @brief   Read back and verify Mode, Gateway, Subnet Mask, MAC, and Source IPv4 registers
 *  @return  ZE_SUCCESS if all registers match FW-Config.h, or error code */
static ze_err_t prv_w5500_net_verify(void) {
    ze_err_t err = ZE_SUCCESS;
    uint8_t mr_rb = 0U;
    uint32_t gar_rb = 0U;
    uint32_t subr_rb = 0U;
    uint8_t mac_rb[ZE_W5500_MAC_ADDR_BYTES] = {0};
    uint32_t sipr_rb = 0U;

    err = ZE_W5500_RegRead8(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_MR, &mr_rb);
    if (ZE_SUCCESS == err) {
        err = ZE_W5500_RegRead32(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_GAR0, &gar_rb);
    }
    if (ZE_SUCCESS == err) {
        err = ZE_W5500_RegRead32(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_SUBR0, &subr_rb);
    }
    if (ZE_SUCCESS == err) {
        err = ZE_W5500_RegReadBuf(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_SHAR0, mac_rb, ZE_W5500_MAC_ADDR_BYTES);
    }
    if (ZE_SUCCESS == err) {
        err = ZE_W5500_RegRead32(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_SIPR0, &sipr_rb);
    }
    if (ZE_SUCCESS != err) {
       ZE_LOGE("W5500 config readback failed (err %d)", err);
        return err;
    }

    if ((0x00U != mr_rb) || (ZE_ETH_GW_IP_ADDR != gar_rb) || (ZE_ETH_SUBNET_MASK != subr_rb) ||
        (0 != memcmp(mac_rb, s_w5500_mac, ZE_W5500_MAC_ADDR_BYTES)) || (ZE_ETH_HOST_IP_ADDR != sipr_rb)) {
        ZE_LOGE("W5500 config verify mismatch: MR=0x%02X GW=0x%08X SUB=0x%08X IP=0x%08X "
                "MAC=%02X:%02X:%02X:%02X:%02X:%02X",
                (unsigned)mr_rb, (unsigned)gar_rb, (unsigned)subr_rb, (unsigned)sipr_rb, (unsigned)mac_rb[0], (unsigned)mac_rb[1],
                (unsigned)mac_rb[2], (unsigned)mac_rb[3], (unsigned)mac_rb[4], (unsigned)mac_rb[5]);
        return ZE_ERR_INVALID_RESPONSE;
    }

    return ZE_SUCCESS;
}

/** @brief   Configure W5500 Mode, Gateway, Subnet Mask, MAC, and Source IPv4 registers and verify immediately
 *  @return  ZE_SUCCESS on success, or specific error code */
static ze_err_t prv_w5500_net_config(void) {
    ze_err_t err = ZE_SUCCESS;
    uint8_t phy_before = 0U;
    uint8_t phy_after = 0U;

    /* Clear Mode Register so Ping Block (PB) and PPPoE are disabled */
    err = ZE_W5500_RegWrite8(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_MR, 0x00U);
    if (ZE_SUCCESS != err) {
        return err;
    }

    /* Configure Gateway IPv4 address from FW-Config.h */
    err = ZE_W5500_RegWrite32(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_GAR0, ZE_ETH_GW_IP_ADDR);
    if (ZE_SUCCESS != err) {
        return err;
    }

    /* Configure Subnet Mask from FW-Config.h */
    err = ZE_W5500_RegWrite32(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_SUBR0, ZE_ETH_SUBNET_MASK);
    if (ZE_SUCCESS != err) {
        return err;
    }

    /* Configure Source Hardware (MAC) address from FW-Config.h */
    err = ZE_W5500_RegWriteBuf(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_SHAR0, s_w5500_mac,
                               ZE_W5500_MAC_ADDR_BYTES);
    if (ZE_SUCCESS != err) {
        return err;
    }

    /* Configure Source IPv4 address from FW-Config.h */
    err = ZE_W5500_RegWrite32(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_SIPR0, ZE_ETH_HOST_IP_ADDR);
    if (ZE_SUCCESS != err) {
        return err;
    }

    /* Verify all network registers immediately after configuration */
    err = prv_w5500_net_verify();
    if (ZE_SUCCESS != err) {
        return err;
    }

    (void)ZE_W5500_RegRead8(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_PHYCFGR, &phy_before);

    /* Force PHY software-configured All-Capable Auto-Negotiation (OPMD=1, OPMDC=111) */
    err = ZE_W5500_RegWrite8(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_PHYCFGR, ZE_W5500_PHY_AUTONEG_RST);
    if (ZE_SUCCESS == err) {
       vTaskDelay(pdMS_TO_TICKS(ZE_W5500_PHY_RESET_WAIT_MS));
        err = ZE_W5500_RegWrite8(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_PHYCFGR, ZE_W5500_PHY_AUTONEG_RUN);
    }
    if (ZE_SUCCESS == err) {
       vTaskDelay(pdMS_TO_TICKS(ZE_W5500_PHY_RESET_WAIT_MS));
        err = ZE_W5500_RegRead8(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_PHYCFGR, &phy_after);
    }
    if (ZE_SUCCESS != err) {
        return err;
    }

    if (0U == (phy_after & (uint8_t)ZE_W5500_PHY_OPMD)) {
       ZE_LOGE("W5500 PHYCFGR verify failed (0x%02X)", (unsigned)phy_after);
        return ZE_ERR_INVALID_RESPONSE;
    }

    ZE_LOGI("W5500 Verified IP=%u.%u.%u.%u GW=%u.%u.%u.%u MAC=%02X:%02X:%02X:%02X:%02X:%02X PHYCFGR=0x%02X->0x%02X",
            (unsigned)((ZE_ETH_HOST_IP_ADDR >> 24U) & 0xFFU), (unsigned)((ZE_ETH_HOST_IP_ADDR >> 16U) & 0xFFU),
            (unsigned)((ZE_ETH_HOST_IP_ADDR >> 8U) & 0xFFU), (unsigned)(ZE_ETH_HOST_IP_ADDR & 0xFFU),
            (unsigned)((ZE_ETH_GW_IP_ADDR >> 24U) & 0xFFU), (unsigned)((ZE_ETH_GW_IP_ADDR >> 16U) & 0xFFU),
            (unsigned)((ZE_ETH_GW_IP_ADDR >> 8U) & 0xFFU), (unsigned)(ZE_ETH_GW_IP_ADDR & 0xFFU), (unsigned)s_w5500_mac[0],
            (unsigned)s_w5500_mac[1], (unsigned)s_w5500_mac[2], (unsigned)s_w5500_mac[3], (unsigned)s_w5500_mac[4],
            (unsigned)s_w5500_mac[5], (unsigned)phy_before, (unsigned)phy_after);

    return ZE_SUCCESS;
}

/** @brief   Poll W5500 PHYCFGR register and log link state transitions
 *  @param   p_was_link_up In/out state tracking previous link status */
static void prv_w5500_poll_phy(inout bool rw_ptr p_was_link_up) {
    uint8_t phy_cfg = 0U;

    if (ZE_SUCCESS != ZE_W5500_RegRead8(&g_ze_w5500_ctrl, ZE_W5500_BSB_COMMON_REG, ZE_W5500_REG_PHYCFGR, &phy_cfg)) {
        return;
    }

    bool is_link_up = (0U != (phy_cfg & (uint8_t)ZE_W5500_PHY_LNK_UP));
    if (is_link_up != (*p_was_link_up)) {
        *p_was_link_up = is_link_up;
        if (is_link_up) {
            uint32_t speed_mbps = (0U != (phy_cfg & (uint8_t)ZE_W5500_PHY_SPD_100M)) ? 100U : 10U;
            const char *p_duplex = (0U != (phy_cfg & (uint8_t)ZE_W5500_PHY_DPX_FULL)) ? "Full" : "Half";
           ZE_LOGI("W5500 Link UP (%u Mbps, %s Duplex)", (unsigned)speed_mbps, p_duplex);
        } else {
           ZE_LOGW("W5500 Link DOWN");
        }
    }
}

/* PUBLIC FUNCTIONS **************************************************************************************************************
 ********************************************************************************************************************************/

/** @brief   FreeRTOS task entry for W5500 Ethernet service
 *  @param   p_pv_parameters Task arguments (unused) */
void ZE_Thread_W5500(void *p_pv_parameters) {
    (void)p_pv_parameters;
    bool is_ready = false;
    bool was_link_up = false;

    while (!is_ready) {
        if ((ZE_SUCCESS == prv_w5500_hw_init()) && (ZE_SUCCESS == prv_w5500_net_config())) {
            is_ready = true;
        } else {
           ZE_LOGW   ("W5500 init retrying in %u ms...", (unsigned)ZE_W5500_RETRY_DELAY_MS);
           vTaskDelay(pdMS_TO_TICKS(ZE_W5500_RETRY_DELAY_MS));
        }
    }

    for (;;) {
       prv_w5500_poll_phy(&was_link_up);
       vTaskDelay        (pdMS_TO_TICKS(ZE_W5500_POLL_INTERVAL_MS));
    }
}

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/