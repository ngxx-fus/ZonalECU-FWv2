set(main_srcs "ZonalECU-FWv2.c")
if(ZE_BUILD_FRONT_ECU OR ZE_BUILD_BACK_ECU_S3)
    list(APPEND main_srcs "W5500_Test.c")
endif()

idf_component_register(
    SRCS ${main_srcs}
    INCLUDE_DIRS "."
    REQUIRES Common ESP-Logger ZE-Services ETH-W5500 ESP-SPI SOME-IP SOME-IP_SD esp_driver_spi esp_driver_gpio esp_timer freertos
    WHOLE_ARCHIVE
)
