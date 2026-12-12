file(GLOB SRCS "*.cpp" "*.c")
idf_component_register(SRCS ${SRCS}
                       INCLUDE_DIRS "." "../../shared"
                       REQUIRES LovyanGFX driver esp_driver_usb_serial_jtag esp_driver_i2s esp_driver_uart esp_driver_i2c esp_driver_sdspi esp_driver_rmt esp_driver_tsens
                                fatfs littlefs sdmmc nvs_flash esp_adc esp_timer bootloader_support esp_wifi esp_netif esp_event lwip app_update esp_partition spi_flash bt libssh2 mbedtls)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Os)
