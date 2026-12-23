/********************************************************************************************************************************
 * @file Config-ESP32.h
 * @ingroup conf
 * @brief Complete standalone configuration for ESP32
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __CONFIG_ESP32_H__
#define __CONFIG_ESP32_H__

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
 * Enable ONE line: the board to build for. Front ECU = W5500 + SOME/IP-SD test, back ECU = ZE-Services.
 ********************************************************************************************************************************/

#define ZE_BUILD_FRONT_ECU_ESP32_EN        ENABLED
#define ZE_BUILD_BACK_ECU_ESP32_EN         DISABLED
#define ZE_BUILD_FRONT_ECU_ESP32S3_EN      DISABLED
#define ZE_BUILD_BACK_ECU_ESP32S3_EN       DISABLED

#define ZE_BUILD_FRONT_ECU_EN              (ZE_BUILD_FRONT_ECU_ESP32_EN + ZE_BUILD_FRONT_ECU_ESP32S3_EN)
#define ZE_BUILD_BACK_ECU_EN               (ZE_BUILD_BACK_ECU_ESP32_EN + ZE_BUILD_BACK_ECU_ESP32S3_EN)

#if ((ZE_BUILD_FRONT_ECU_EN + ZE_BUILD_BACK_ECU_EN) != 1U)
    #error "Invalid Config-ESP32.h: enable exactly one ZE_BUILD_*_ECU_*_EN"
#endif

/* MACROS/USER CONFIG (PURE EN/DIS) **********************************************************************************************
 * Free user toggles for ESP32. Enable/disable based on which modules you want active in your build/test branch.
 ********************************************************************************************************************************/

/** Enable:  During development/debugging to catch NULL pointers and invalid arguments via ZE_PARAM_CHECK_EN.
 *  Disable: In release builds when flash/CPU overhead of parameter validation is not desired. */
#define ZE_PARAM_CHECK_EN                  ENABLED

/** Enable:  When UART/console ZE_LOG* diagnostics are needed (required by FreeRTOS, CAN-Classic).
 *  Disable: For silent/headless builds; automatically disables dependent FreeRTOS and CAN services. */
#define ZE_SUPPORT_LOGGER_EN               ENABLED

/** Enable:  When ESP-Mem memory helpers are needed (required by Flash, FreeRTOS, and Service).
 *  Disable: For minimal builds without memory helpers; automatically disables Flash and FreeRTOS. */
#define ZE_SUPPORT_MEM_EN                  ENABLED

/** Enable:  When ESP-GPIO peripheral control is used (ESP32 supports subset of pins via ZE_GPIO_TARGET_MASK_*).
 *  Disable: When no GPIO-controlled peripheral is active. */
#define ZE_SUPPORT_GPIO_EN                 ENABLED

/** Enable:  When spinlock/RTOS mutex synchronization is needed for shared buses or concurrent tasks.
 *  Disable: In single-threaded or lock-free test builds where no shared-resource locking is required. */
#define ZE_SUPPORT_MUTEX_EN                ENABLED

/** Enable:  When ESP-TWAI (Classical CAN) hardware driver is used for CAN bus communication/testing.
 *  Disable: When CAN hardware is absent or when testing Ethernet/SOME/IP branches without CAN. */
#define ZE_SUPPORT_TWAI_EN                 ENABLED

/** Enable:  When ESP-IPC inter-core messaging between CPU0 and CPU1 is needed.
 *  Disable: In single-core tests or branches that do not use inter-processor communication. */
#define ZE_SUPPORT_IPC_EN                  ENABLED

/** Enable:  When SOME/IP protocol serialization and service discovery stack are needed.
 *  Disable: When testing only lower layers (CAN-Classic or raw W5500 Ethernet) without SOME/IP. */
#define ZE_SUPPORT_SOMEIP_EN               ENABLED

/** ESP-SPI_b (ESP32-S3 GDMA) is not supported on ESP32. */
#define ZE_SUPPORT_SPI_B_EN                DISABLED      /*!< DO NOT CHANGE! */

/* MACROS/MIXED CONFIG (SEMI-AUTO) ***********************************************************************************************
 * Automatically derived flags based on user toggles and ESP32 target constraints.
 ********************************************************************************************************************************/

#define ZE_SUPPORT_PSRAM_EN                DISABLED      /*!< DO NOT CHANGE! ESP32-S3 only in current config */

/** Enable:  When 64KB persistent flash storage (ESP-Flash) is needed (requires ZE_SUPPORT_MEM_EN).
 *  Disable: When flash storage is not tested in the current branch. */
#if (ENABLED == ZE_SUPPORT_MEM_EN)
    #define ZE_SUPPORT_FLASH_EN            ENABLED
#else
    #define ZE_SUPPORT_FLASH_EN            DISABLED      /*!< DO NOT CHANGE! */
#endif

/** Enable:  When ESP-FreeRTOS task/queue wrappers are used (requires ZE_SUPPORT_MEM_EN and ZE_SUPPORT_LOGGER_EN).
 *  Disable: In bare-metal/no-RTOS unit tests; automatically disables CAN-Classic service. */
#if (ENABLED == ZE_SUPPORT_MEM_EN) && (ENABLED == ZE_SUPPORT_LOGGER_EN)
    #define ZE_SUPPORT_FREERTOS_EN         ENABLED
#else
    #define ZE_SUPPORT_FREERTOS_EN         DISABLED      /*!< DO NOT CHANGE! */
#endif

#define ZE_SUPPORT_W5500_B_EN              DISABLED      /*!< DO NOT CHANGE! ESP32-S3 GDMA only */

/** Enable:  To auto-start the CAN-Classic service task in Service.c (requires TWAI, FreeRTOS, and LOGGER).
 *  Disable: When isolating Ethernet/SOME-IP tests without CAN bus traffic (source still compiles). */
#if (ENABLED == ZE_SUPPORT_TWAI_EN) && (ENABLED == ZE_SUPPORT_FREERTOS_EN) && (ENABLED == ZE_SUPPORT_LOGGER_EN)
    #define ZE_CAN_CLASSIC_EN              ENABLED
#else
    #define ZE_CAN_CLASSIC_EN              DISABLED      /*!< DO NOT CHANGE! */
#endif

#define ZE_ETHERNET_B_EN                   DISABLED      /*!< DO NOT CHANGE! ESP32-S3 only */
#define ZE_SOMEIP_SRV_EN                   DISABLED      /*!< DO NOT CHANGE! */

/* MACROS/AUTO RESOLVED & CHECKS *************************************************************************************************
 * Automatically derived flags and compile-time dependency guards. Do not edit manually.
 ********************************************************************************************************************************/

#define ZE_SRV_ETHERNET_EN                 DISABLED      /*!< DO NOT CHANGE! */
#define ZE_SRV_SOMEIP_EN                   DISABLED      /*!< DO NOT CHANGE! */

/* MACROS/NETWORK & TARGET PINOUT ************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_CAN_ID                          (0xEC0BU)     /*!< ESP32 node CAN ID (29-bit extended) */

#define IP_ADDR(oct0, oct1, oct2, oct3)    0x##oct0##oct1##oct2##oct3##U
#define IP_HEX(a, b, c, d, e, f)           0x##a##b##c##d##e##f##LLU
#define MAC_BYTE(mac, idx)                 ((uint8_t)(((uint64_t)(mac) >> ((5U - (idx)) * 8U)) & 0xFFU))
#define MAC_ADDR_ARRAY(mac)                                                                                                      \
    {                                                                                                                            \
       MAC_BYTE((mac), 0U), MAC_BYTE((mac), 1U), MAC_BYTE((mac), 2U),                                                            \
       MAC_BYTE((mac), 3U), MAC_BYTE((mac), 4U), MAC_BYTE((mac), 5U),                                                            \
    }

/* Octets are hex. Front ECU: 10.0.0.30, back ECU: 10.0.0.40 */
#if (ENABLED == ZE_BUILD_FRONT_ECU_EN)
    #define ZE_ETH_MAC_ADDR                IP_HEX(02, 5a, 45, 00, 00, 01)
    #define ZE_ETH_HOST_IP_ADDR            IP_ADDR(0A, 00, 00, 1E)
#else
    #define ZE_ETH_MAC_ADDR                IP_HEX(fc, 01, 2c, cf, d5, 4c)
    #define ZE_ETH_HOST_IP_ADDR            IP_ADDR(0A, 00, 00, 28)
#endif
#define ZE_ETH_MAC_ARRAY                   MAC_ADDR_ARRAY(ZE_ETH_MAC_ADDR)
#define ZE_ETH_GW_IP_ADDR                  IP_ADDR(0A, 00, 00, 01)
#define ZE_ETH_SUBNET_MASK                 IP_ADDR(FF, FF, FF, 00)
#define ZE_ETH_HOST_PORT                   0x19

#define ZE_GPIO_TARGET_PIN_MAX             (39U)         /*!< ESP32 highest GPIO index */
#define ZE_GPIO_TARGET_MASK_LOW            (0x0EEFF03FU) /*!< ESP32 valid GPIO0..31 (excludes 6..11 flash, 20, 24, 28..31) */
#define ZE_GPIO_TARGET_MASK_HIGH           (0x000000FFU) /*!< ESP32 valid GPIO32..39 (34..39 input-only) */
#define PIN_W5500_SCLK                     14U           /* G14 */
#define PIN_W5500_SCS                      15U           /* G15 */
#define PIN_W5500_INT                      26U           /* G26 */
#define PIN_W5500_MOSI                     13U           /* G13 */
#define PIN_W5500_RST                      27U           /* G27 */
#define PIN_W5500_MISO                     12U           /* G12 */

#define ZE_GPIO_PIN_IS_VALID(pin)                                                                                                \
    (((uint32_t)(pin) < 32U) ? (((ZE_GPIO_TARGET_MASK_LOW >> (uint32_t)(pin)) & 1U) != 0U)                                       \
                             : (((uint32_t)(pin) <= ZE_GPIO_TARGET_PIN_MAX) &&                                                   \
                                (((ZE_GPIO_TARGET_MASK_HIGH >> ((uint32_t)(pin) - 32U)) & 1U) != 0U)))

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __CONFIG_ESP32_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/
