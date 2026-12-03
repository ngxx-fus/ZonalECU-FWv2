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

#define DISABLED      (0U)
#define INVALID       (0U)
#define VALID         (1U)
#define ENABLED       (1U)
#define FALSE         (0U)
#define TRUE          (1U)
#define LITTLE_ENDIAN (0U)
#define BIG_ENDIAN    (1U)

/* MACROS/COMMON *****************************************************************************************************************
 ********************************************************************************************************************************/

#define ZE_ESP_ENDIAN     LITTLE_ENDIAN
#define ZE_STM_ENDIAN     LITTLE_ENDIAN
#define ZE_ETH_ENDIAN     BIG_ENDIAN
#define ZE_PARAM_CHECK_EN ENABLED

#if (VALID == CONFIG_IDF_TARGET_ESP32S3)
    #define ZE_SRV_ETHERNET_EN              DISABLED /*!< Enable/Disable Ethernet (W5500) service (ESP32-S3 GDMA) */
    #define ZE_SRV_SOMEIP_EN                DISABLED /*!< Enable/Disable SOME/IP service */
#else
    #define ZE_SRV_ETHERNET_EN              DISABLED /*!< Disabled on non-S3 targets (no GDMA) */
    #define ZE_SRV_SOMEIP_EN                DISABLED /*!< Enable/Disable SOME/IP service */
#endif

#define IP_ADDR(oct0, oct1, oct2, oct3) 0x##oct0##oct1##oct2##oct3##U
#define IP_HEX(a, b, c, d, e, f)        0x##a##b##c##d##e##f##LLU
#define MAC_BYTE(mac, idx)              ((uint8_t)(((uint64_t)(mac) >> ((5U - (idx)) * 8U)) & 0xFFU))
#define MAC_ADDR_ARRAY(mac)                                                                                                      \
    {                                                                                                                            \
       MAC_BYTE((mac), 0U), MAC_BYTE((mac), 1U), MAC_BYTE((mac), 2U),                                                            \
       MAC_BYTE((mac), 3U), MAC_BYTE((mac), 4U), MAC_BYTE((mac), 5U),                                                            \
    }

#define ZE_ETH_MAC_ADDR                 IP_HEX(fc, 01, 2c, cf, d5, 4c)
#define ZE_ETH_MAC_ARRAY                MAC_ADDR_ARRAY(ZE_ETH_MAC_ADDR)
#define ZE_ETH_GW_IP_ADDR               IP_ADDR(0A, 00, 00, 01)
#define ZE_ETH_SUBNET_MASK              IP_ADDR(FF, FF, FF, 00)
#define ZE_ETH_HOST_IP_ADDR             IP_ADDR(0A, 00, 00, 28)
#define ZE_ETH_HOST_PORT                0x19

#if (VALID == CONFIG_IDF_TARGET_ESP32S3) && (VALID == ESP_PLATFORM)
    #define PIN_W5500_SCLK 12U /* G12 */
    #define PIN_W5500_SCS  10U /* G10 */
    #define PIN_W5500_INT  14U /* G14 */
    #define PIN_W5500_MOSI 11U /* G11 */
    #define PIN_W5500_RST  21U /* G21 */
    #define PIN_W5500_MISO 13U /* G13 */
#elif (VALID == CONFIG_IDF_TARGET_ESP32) && (VALID == ESP_PLATFORM)
    #define PIN_W5500_SCLK 14U /* G14 */
    #define PIN_W5500_SCS  15U /* G15 */
    #define PIN_W5500_INT  26U /* G26 */
    #define PIN_W5500_MOSI 13U /* G13 */
    #define PIN_W5500_RST  27U /* G27 */
    #define PIN_W5500_MISO 12U /* G12 */
#else
    #define PIN_W5500_SCLK                  (-1)     /* NOT DEFINED */
    #define PIN_W5500_SCS                   (-1)     /* NOT DEFINED */
    #define PIN_W5500_INT                   (-1)     /* NOT DEFINED */
    #define PIN_W5500_MOSI                  (-1)     /* NOT DEFINED */
    #define PIN_W5500_RST                   (-1)     /* NOT DEFINED */
    #define PIN_W5500_MISO                  (-1)     /* NOT DEFINED */
#endif

/* GUARD/END *********************************************************************************************************************
 ********************************************************************************************************************************/

#endif /* __CONF_FW-CONFIG_H__ */

/* EOF ***************************************************************************************************************************
 ********************************************************************************************************************************/