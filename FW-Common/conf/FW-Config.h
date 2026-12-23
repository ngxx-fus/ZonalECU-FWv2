/********************************************************************************************************************************
 * @file FW-Config.h
 * @ingroup conf
 * @brief Header file for FW-Config
 ********************************************************************************************************************************/

/* GUARD/BEGIN *******************************************************************************************************************
 ********************************************************************************************************************************/

#ifndef __FW_CONFIG_H__
#define __FW_CONFIG_H__

/* MACROS/BASICS *****************************************************************************************************************
 ********************************************************************************************************************************/

#define DISABLED         (0U)
#define INVALID          (0U)
#define VALID            (1U)
#define ENABLED          (1U)
#define FALSE            (0U)
#define TRUE             (1U)
#define LITTLE_ENDIAN    (0U)
#define BIG_ENDIAN       (1U)

/* MACROS/COMMON *****************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_ESP_ENDIAN                      LITTLE_ENDIAN
#define ZE_STM_ENDIAN                      LITTLE_ENDIAN
#define ZE_ETH_ENDIAN                      BIG_ENDIAN

/* MACROS/ECU SELECTION **********************************************************************************************************
 * Enable ONE line: the board to build for. Front ECU = W5500 + SOME/IP-SD test, back ECU = ZE-Services.
 ********************************************************************************************************************************/

#define ZE_BUILD_FRONT_ECU_ESP32_EN        DISABLED
#define ZE_BUILD_BACK_ECU_ESP32_EN         DISABLED
#define ZE_BUILD_FRONT_ECU_ESP32S3_EN      DISABLED
#define ZE_BUILD_BACK_ECU_ESP32S3_EN       ENABLED

#define ZE_BUILD_FRONT_ECU_EN              (ZE_BUILD_FRONT_ECU_ESP32_EN + ZE_BUILD_FRONT_ECU_ESP32S3_EN)
#define ZE_BUILD_BACK_ECU_EN               (ZE_BUILD_BACK_ECU_ESP32_EN + ZE_BUILD_BACK_ECU_ESP32S3_EN)

#if ((ZE_BUILD_FRONT_ECU_EN + ZE_BUILD_BACK_ECU_EN) != 1U)
    #error "Invalid FW-Config.h: enable exactly one ZE_BUILD_*_ECU_*_EN"
#endif

/* MACROS/USER CONFIG (PURE EN/DIS) **********************************************************************************************
 * Free user toggles. Enable/disable based on which modules you want active in your build/test branch.
 ********************************************************************************************************************************/

/** Enable:  During development/debugging to catch NULL pointers and invalid arguments via ZE_PARAM_CHECK_EN.
 *  Disable: In release builds when flash/CPU overhead of parameter validation is not desired. */
#define ZE_PARAM_CHECK_EN                  ENABLED

/** Enable:  When UART/console ZE_LOG* diagnostics are needed (required by FreeRTOS, W5500_b, CAN-Classic).
 *  Disable: For silent/headless builds; automatically disables dependent FreeRTOS, W5500_b, and CAN services. */
#define ZE_SUPPORT_LOGGER_EN               ENABLED

/** Enable:  When ESP-Mem memory helpers are needed (required by Flash, FreeRTOS, W5500_b, and Service).
 *  Disable: For minimal builds without memory helpers; automatically disables Flash, FreeRTOS, W5500_b. */
#define ZE_SUPPORT_MEM_EN                  ENABLED

/** Enable:  When ESP-GPIO peripheral control is used (required by ETH-W5500_b; ESP32 supports subset of pins via ZE_GPIO_TARGET_MASK_*).
 *  Disable: When no GPIO-controlled peripheral is active; automatically disables ETH-W5500_b. */
#define ZE_SUPPORT_GPIO_EN                 ENABLED

/** Enable:  When spinlock/RTOS mutex synchronization is needed for shared buses or concurrent tasks.
 *  Disable: In single-threaded or lock-free test builds where no shared-resource locking is required. */
#define ZE_SUPPORT_MUTEX_EN                ENABLED

/** Enable:  When ESP-TWAI (Classical CAN) hardware driver is used for CAN bus communication/testing.
 *  Disable: When CAN hardware is absent or when testing Ethernet/SOME-IP branches without CAN. */
#define ZE_SUPPORT_TWAI_EN                 DISABLED

/** Enable:  When ESP-IPC inter-core messaging between CPU0 and CPU1 is needed.
 *  Disable: In single-core tests or branches that do not use inter-processor communication. */
#define ZE_SUPPORT_IPC_EN                  ENABLED

/** Enable:  When SOME/IP protocol serialization and service discovery stack are needed.
 *  Disable: When testing only lower layers (CAN-Classic or raw W5500 Ethernet) without SOME/IP. */
#define ZE_SUPPORT_SOMEIP_EN               ENABLED

/** Enable:  To compile bare-metal ESP-SPI_b (ESP32-S3 GDMA); required by ETH-W5500_b.
 *  Disable: To skip compiling ESP-SPI_b (and automatically skip ETH-W5500_b) when testing non-SPI_b branches. */
#define ZE_SUPPORT_SPI_B_EN                DISABLED

/* MACROS/MIXED CONFIG (SEMI-AUTO) ***********************************************************************************************
 * User-configurable (ENABLED/DISABLED) ONLY when all required dependencies and target constraints are met.
 ********************************************************************************************************************************/

/** Enable:  When external PSRAM (ESP-PSRAM) is needed (ESP32-S3 only).
 *  Disable: On non-S3 targets without external PSRAM or when testing internal-RAM-only builds. */
#if (VALID == CONFIG_IDF_TARGET_ESP32S3)
    #define ZE_SUPPORT_PSRAM_EN                ENABLED
#else
    #define ZE_SUPPORT_PSRAM_EN                DISABLED      /*!< DO NOT CHANGE! */
#endif

/** Enable:  When 64KB persistent flash storage (ESP-Flash) is needed (requires ZE_SUPPORT_MEM_EN).
 *  Disable: When flash storage is not tested in the current branch. */
#if (ENABLED == ZE_SUPPORT_MEM_EN)
    #define ZE_SUPPORT_FLASH_EN                ENABLED
#else
    #define ZE_SUPPORT_FLASH_EN                DISABLED      /*!< DO NOT CHANGE! */
#endif

/** Enable:  When ESP-FreeRTOS task/queue wrappers are used (requires ZE_SUPPORT_MEM_EN and ZE_SUPPORT_LOGGER_EN).
 *  Disable: In bare-metal/no-RTOS unit tests; automatically disables CAN-Classic service. */
#if (ENABLED == ZE_SUPPORT_MEM_EN) && (ENABLED == ZE_SUPPORT_LOGGER_EN)
    #define ZE_SUPPORT_FREERTOS_EN             ENABLED
#else
    #define ZE_SUPPORT_FREERTOS_EN             DISABLED      /*!< DO NOT CHANGE! */
#endif

/** Enable:  To compile ETH-W5500_b driver (requires SPI_B, GPIO, MEM, and LOGGER enabled).
 *  Disable: To skip compiling ETH-W5500_b & W5500_b service when testing non-Ethernet branches. */
#if (ENABLED == ZE_SUPPORT_SPI_B_EN) && (ENABLED == ZE_SUPPORT_GPIO_EN) && (ENABLED == ZE_SUPPORT_MEM_EN) &&                     \
        (ENABLED == ZE_SUPPORT_LOGGER_EN)
    #define ZE_SUPPORT_W5500_B_EN              ENABLED
#else
    #define ZE_SUPPORT_W5500_B_EN              DISABLED      /*!< DO NOT CHANGE! */
#endif

/** Enable:  To auto-start the CAN-Classic service task in Service.c (requires TWAI, FreeRTOS, and LOGGER).
 *  Disable: When isolating Ethernet/SOME-IP tests without CAN bus traffic (source still compiles). */
#if (ENABLED == ZE_SUPPORT_TWAI_EN) && (ENABLED == ZE_SUPPORT_FREERTOS_EN) && (ENABLED == ZE_SUPPORT_LOGGER_EN)
    #define ZE_CAN_CLASSIC_EN                  ENABLED
#else
    #define ZE_CAN_CLASSIC_EN                  DISABLED      /*!< DO NOT CHANGE! */
#endif

/** Enable:  To auto-start the W5500_b Ethernet service task (requires ESP32-S3, SPI_B, and W5500_B).
 *  Disable: When testing CAN-Classic or other modules without W5500 hardware attached. */
#if (VALID == CONFIG_IDF_TARGET_ESP32S3) && (ENABLED == ZE_SUPPORT_SPI_B_EN) && (ENABLED == ZE_SUPPORT_W5500_B_EN)
    #define ZE_ETHERNET_B_EN                   ENABLED
#else
    #define ZE_ETHERNET_B_EN                   DISABLED      /*!< DO NOT CHANGE! */
#endif

/** Enable:  To auto-start the SOME/IP service task (requires ZE_ETHERNET_B_EN and ZE_SUPPORT_SOMEIP_EN).
 *  Disable: When testing raw W5500 Ethernet or CAN-Classic only without SOME/IP traffic. */
#if (ENABLED == ZE_ETHERNET_B_EN) && (ENABLED == ZE_SUPPORT_SOMEIP_EN)
    #define ZE_SOMEIP_SRV_EN                   ENABLED
#else
    #define ZE_SOMEIP_SRV_EN                   DISABLED      /*!< DO NOT CHANGE! */
#endif

/* MACROS/AUTO RESOLVED & CHECKS *************************************************************************************************
 * Automatically derived flags and compile-time dependency guards. Do not edit manually.
 ********************************************************************************************************************************/

#if (ENABLED == ZE_ETHERNET_B_EN) && (VALID == CONFIG_IDF_TARGET_ESP32S3)
    #define ZE_SRV_ETHERNET_EN                 ENABLED       /*!< DO NOT CHANGE! Auto-synced with ZE_ETHERNET_B_EN */
#else
    #define ZE_SRV_ETHERNET_EN                 DISABLED      /*!< DO NOT CHANGE! */
#endif

#if (ENABLED == ZE_SOMEIP_SRV_EN)
    #define ZE_SRV_SOMEIP_EN                   ENABLED       /*!< DO NOT CHANGE! Auto-synced with ZE_SOMEIP_SRV_EN */
#else
    #define ZE_SRV_SOMEIP_EN                   DISABLED      /*!< DO NOT CHANGE! */
#endif

#if (ENABLED == ZE_SUPPORT_PSRAM_EN) && (VALID != CONFIG_IDF_TARGET_ESP32S3)
    #error "Invalid FW-Config.h: ZE_SUPPORT_PSRAM_EN requires ESP32-S3 (external RAM)"
#endif

#if (ENABLED == ZE_SUPPORT_W5500_B_EN) && (ENABLED != ZE_SUPPORT_SPI_B_EN)
    #error "Invalid FW-Config.h: ZE_SUPPORT_W5500_B_EN requires ZE_SUPPORT_SPI_B_EN == ENABLED"
#endif

#if (ENABLED == ZE_ETHERNET_B_EN) && ((VALID != CONFIG_IDF_TARGET_ESP32S3) || (ENABLED != ZE_SUPPORT_W5500_B_EN))
    #error "Invalid FW-Config.h: ZE_ETHERNET_B_EN requires ESP32-S3 and ZE_SUPPORT_W5500_B_EN == ENABLED"
#endif

#if (ENABLED == ZE_SOMEIP_SRV_EN) && ((ENABLED != ZE_ETHERNET_B_EN) || (ENABLED != ZE_SUPPORT_SOMEIP_EN))
    #error "Invalid FW-Config.h: ZE_SOMEIP_SRV_EN requires ZE_ETHERNET_B_EN and ZE_SUPPORT_SOMEIP_EN == ENABLED"
#endif

/* MACROS/NETWORK & TARGET PINOUT ************************************************************************************************
 ********************************************************************************************************************************/

#if (VALID == CONFIG_IDF_TARGET_ESP32S3)
    #define ZE_CAN_ID                          (0xEC0AU)     /*!< ESP32-S3 node CAN ID (29-bit extended) */
#elif (VALID == CONFIG_IDF_TARGET_ESP32)
    #define ZE_CAN_ID                          (0xEC0BU)     /*!< ESP32 node CAN ID (29-bit extended) */
#elif defined(STM32F103xB) || defined(STM32F1)
    #define ZE_CAN_ID                          (0xEC1AU)     /*!< STM32F103 node CAN ID (29-bit extended) */
#else
    #define ZE_CAN_ID                          (0xECFFU)     /*!< Fallback node CAN ID */
#endif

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
    #define ZE_ETH_MAC_ADDR                    IP_HEX(02, 5a, 45, 00, 00, 01)
    #define ZE_ETH_HOST_IP_ADDR                IP_ADDR(0A, 00, 00, 1E)
#else
    #define ZE_ETH_MAC_ADDR                    IP_HEX(fc, 01, 2c, cf, d5, 4c)
    #define ZE_ETH_HOST_IP_ADDR                IP_ADDR(0A, 00, 00, 28)
#endif
#define ZE_ETH_MAC_ARRAY                   MAC_ADDR_ARRAY(ZE_ETH_MAC_ADDR)
#define ZE_ETH_GW_IP_ADDR                  IP_ADDR(0A, 00, 00, 01)
#define ZE_ETH_SUBNET_MASK                 IP_ADDR(FF, FF, FF, 00)
#define ZE_ETH_HOST_PORT                   0x19

#if (VALID == CONFIG_IDF_TARGET_ESP32S3) && (VALID == ESP_PLATFORM)
    #define ZE_GPIO_TARGET_PIN_MAX             (48U)         /*!< ESP32-S3 highest GPIO index */
    #define ZE_GPIO_TARGET_MASK_LOW            (0xFC3FFFFFU) /*!< ESP32-S3 valid GPIO0..31 (excludes 22..25) */
    #define ZE_GPIO_TARGET_MASK_HIGH           (0x0001FFFFU) /*!< ESP32-S3 valid GPIO32..48 */
    #define PIN_W5500_SCLK                     12U           /* G12 */
    #define PIN_W5500_SCS                      10U           /* G10 */
    #define PIN_W5500_INT                      14U           /* G14 */
    #define PIN_W5500_MOSI                     11U           /* G11 */
    #define PIN_W5500_RST                      21U           /* G21 */
    #define PIN_W5500_MISO                     13U           /* G13 */
#elif (VALID == CONFIG_IDF_TARGET_ESP32) && (VALID == ESP_PLATFORM)
    #define ZE_GPIO_TARGET_PIN_MAX             (39U)         /*!< ESP32 highest GPIO index */
    #define ZE_GPIO_TARGET_MASK_LOW            (0x0EEFF03FU) /*!< ESP32 valid GPIO0..31 (excludes 6..11 flash, 20, 24, 28..31) */
    #define ZE_GPIO_TARGET_MASK_HIGH           (0x000000FFU) /*!< ESP32 valid GPIO32..39 (34..39 input-only) */
    #define PIN_W5500_SCLK                     14U           /* G14 */
    #define PIN_W5500_SCS                      15U           /* G15 */
    #define PIN_W5500_INT                      26U           /* G26 */
    #define PIN_W5500_MOSI                     13U           /* G13 */
    #define PIN_W5500_RST                      27U           /* G27 */
    #define PIN_W5500_MISO                     12U           /* G12 */
#else
    #define ZE_GPIO_TARGET_PIN_MAX             (0U)          /*!< Non-ESP target */
    #define ZE_GPIO_TARGET_MASK_LOW            (0x00000000U)
    #define ZE_GPIO_TARGET_MASK_HIGH           (0x00000000U)
    #define PIN_W5500_SCLK                     (-1)          /* NOT DEFINED */
    #define PIN_W5500_SCS                      (-1)          /* NOT DEFINED */
    #define PIN_W5500_INT                      (-1)          /* NOT DEFINED */
    #define PIN_W5500_MOSI                     (-1)          /* NOT DEFINED */
    #define PIN_W5500_RST                      (-1)          /* NOT DEFINED */
    #define PIN_W5500_MISO                     (-1)          /* NOT DEFINED */
#endif

#define ZE_GPIO_PIN_IS_VALID(pin)                                                                                                \
    (((uint32_t)(pin) < 32U) ? (((ZE_GPIO_TARGET_MASK_LOW >> (uint32_t)(pin)) & 1U) != 0U)                                       \
                             : (((uint32_t)(pin) <= ZE_GPIO_TARGET_PIN_MAX) &&                                                   \
                                (((ZE_GPIO_TARGET_MASK_HIGH >> ((uint32_t)(pin) - 32U)) & 1U) != 0U)))

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __CONF_FW-CONFIG_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/