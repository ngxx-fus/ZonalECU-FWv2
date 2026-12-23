/********************************************************************************************************************************
 * @file Config-STM32F103.h
 * @ingroup conf
 * @brief Complete standalone configuration for STM32F103C8T6
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __CONFIG_STM32F103_H__
#define __CONFIG_STM32F103_H__

/* MACROS/BASICS *****************************************************************************************************************
 ********************************************************************************************************************************/

#define DISABLED                           (0U)
#define INVALID                            (0U)
#define VALID                              (1U)
#define ENABLED                            (1U)
#define FALSE                              (0U)
#define TRUE                               (1U)
#define LITTLE_ENDIAN                      (0U)
#define BIG_ENDIAN                         (1U)

/* MACROS/COMMON *****************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_ESP_ENDIAN                      LITTLE_ENDIAN
#define ZE_STM_ENDIAN                      LITTLE_ENDIAN
#define ZE_ETH_ENDIAN                      BIG_ENDIAN

/* MACROS/ECU SELECTION **********************************************************************************************************
 * STM32F103 acts as a real-time CAN sub-ECU; ESP ECU selection flags remain disabled.
 ********************************************************************************************************************************/

#define ZE_BUILD_FRONT_ECU_ESP32_EN        DISABLED
#define ZE_BUILD_BACK_ECU_ESP32_EN         DISABLED
#define ZE_BUILD_FRONT_ECU_ESP32S3_EN      DISABLED
#define ZE_BUILD_BACK_ECU_ESP32S3_EN       DISABLED
#define ZE_BUILD_FRONT_ECU_EN              (0U)
#define ZE_BUILD_BACK_ECU_EN               (0U)

/* MACROS/USER CONFIG (PURE EN/DIS) **********************************************************************************************
 * Free user toggles for STM32F103C8T6.
 ********************************************************************************************************************************/

/** Enable:  During development/debugging to catch NULL pointers and invalid arguments via ZE_PARAM_CHECK_EN.
 *  Disable: In release builds when flash/CPU overhead of parameter validation is not desired. */
#define ZE_PARAM_CHECK_EN                  ENABLED

/** Enable:  When UART/console ZE_LOG* diagnostics are needed.
 *  Disable: For silent/headless builds. */
#define ZE_SUPPORT_LOGGER_EN               ENABLED

/** Enable:  When memory helpers are needed. */
#define ZE_SUPPORT_MEM_EN                  ENABLED

/** Enable:  When GPIO peripheral control is used. */
#define ZE_SUPPORT_GPIO_EN                 ENABLED

/** Enable:  When mutex synchronization is needed. */
#define ZE_SUPPORT_MUTEX_EN                DISABLED

/** Enable:  When CAN hardware driver is used for CAN bus communication. */
#define ZE_SUPPORT_TWAI_EN                 ENABLED

/** ESP-only / Ethernet features disabled on STM32F103. */
#define ZE_SUPPORT_IPC_EN                  DISABLED
#define ZE_SUPPORT_SOMEIP_EN               DISABLED
#define ZE_SUPPORT_SPI_B_EN                DISABLED      /*!< DO NOT CHANGE! */

/* MACROS/MIXED CONFIG (SEMI-AUTO) ***********************************************************************************************
 * Automatically derived flags based on STM32F103 user toggles and target constraints.
 ********************************************************************************************************************************/

#define ZE_SUPPORT_PSRAM_EN                DISABLED      /*!< DO NOT CHANGE! */
#define ZE_SUPPORT_FLASH_EN                DISABLED      /*!< DO NOT CHANGE! */
#define ZE_SUPPORT_FREERTOS_EN             DISABLED      /*!< DO NOT CHANGE! */
#define ZE_SUPPORT_W5500_B_EN              DISABLED      /*!< DO NOT CHANGE! */

#if (ENABLED == ZE_SUPPORT_TWAI_EN) && (ENABLED == ZE_SUPPORT_LOGGER_EN)
    #define ZE_CAN_CLASSIC_EN              ENABLED
#else
    #define ZE_CAN_CLASSIC_EN              DISABLED      /*!< DO NOT CHANGE! */
#endif

#define ZE_ETHERNET_B_EN                   DISABLED      /*!< DO NOT CHANGE! */
#define ZE_SOMEIP_SRV_EN                   DISABLED      /*!< DO NOT CHANGE! */

/* MACROS/AUTO RESOLVED & CHECKS *************************************************************************************************
 * Automatically derived flags and compile-time dependency guards. Do not edit manually.
 ********************************************************************************************************************************/

#define ZE_SRV_ETHERNET_EN                 DISABLED      /*!< DO NOT CHANGE! */
#define ZE_SRV_SOMEIP_EN                   DISABLED      /*!< DO NOT CHANGE! */

/* MACROS/NETWORK & TARGET PINOUT ************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_CAN_ID                          (0xEC1AU)     /*!< STM32F103 node CAN ID (29-bit extended) */

#define IP_ADDR(oct0, oct1, oct2, oct3)    0x##oct0##oct1##oct2##oct3##U
#define IP_HEX(a, b, c, d, e, f)           0x##a##b##c##d##e##f##LLU
#define MAC_BYTE(mac, idx)                 ((uint8_t)(((uint64_t)(mac) >> ((5U - (idx)) * 8U)) & 0xFFU))
#define MAC_ADDR_ARRAY(mac)                                                                                                      \
    {                                                                                                                            \
       MAC_BYTE((mac), 0U), MAC_BYTE((mac), 1U), MAC_BYTE((mac), 2U),                                                            \
       MAC_BYTE((mac), 3U), MAC_BYTE((mac), 4U), MAC_BYTE((mac), 5U),                                                            \
    }

#define ZE_ETH_MAC_ADDR                    IP_HEX(02, 5a, 45, 00, 00, 02)
#define ZE_ETH_HOST_IP_ADDR                IP_ADDR(0A, 00, 00, 29)
#define ZE_ETH_MAC_ARRAY                   MAC_ADDR_ARRAY(ZE_ETH_MAC_ADDR)
#define ZE_ETH_GW_IP_ADDR                  IP_ADDR(0A, 00, 00, 01)
#define ZE_ETH_SUBNET_MASK                 IP_ADDR(FF, FF, FF, 00)
#define ZE_ETH_HOST_PORT                   0x19

#define ZE_GPIO_TARGET_PIN_MAX             (0U)          /*!< Non-ESP target */
#define ZE_GPIO_TARGET_MASK_LOW            (0x00000000U)
#define ZE_GPIO_TARGET_MASK_HIGH           (0x00000000U)
#define PIN_W5500_SCLK                     (-1)          /* NOT DEFINED */
#define PIN_W5500_SCS                      (-1)          /* NOT DEFINED */
#define PIN_W5500_INT                      (-1)          /* NOT DEFINED */
#define PIN_W5500_MOSI                     (-1)          /* NOT DEFINED */
#define PIN_W5500_RST                      (-1)          /* NOT DEFINED */
#define PIN_W5500_MISO                     (-1)          /* NOT DEFINED */

#define ZE_GPIO_PIN_IS_VALID(pin)          (0 != 0)

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __CONFIG_STM32F103_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/
