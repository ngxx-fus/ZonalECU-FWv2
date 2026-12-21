idf_component_register(
    SRCS "ZonalECU-FWv2.c" "W5500_Test.c"
    INCLUDE_DIRS "."
    REQUIRES Common ESP-Logger ZE-Services ETH-W5500 ESP-SPI SOME-IP SOME-IP_SD esp_driver_spi esp_driver_gpio esp_timer freertos
    WHOLE_ARCHIVE
)
