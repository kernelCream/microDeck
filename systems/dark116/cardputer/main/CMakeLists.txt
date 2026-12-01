file(GLOB MAIN_SRCS "*.cpp")
file(GLOB CORE_SRCS "../../core/*.cpp" "../../core/shell/*.cpp" "../../core/cmds/*.cpp")
idf_component_register(SRCS ${MAIN_SRCS} ${CORE_SRCS} "../../shared/vt.cpp"
                       INCLUDE_DIRS "." "../../core" "../../shared"
                       REQUIRES LovyanGFX littlefs driver esp_driver_i2s esp_driver_uart esp_driver_i2c esp_driver_sdspi
                                esp_driver_usb_serial_jtag esp_driver_tsens fatfs sdmmc nvs_flash esp_adc esp_timer esp_wifi
                                esp_netif esp_event lwip mbedtls esp_partition spi_flash bootloader_support app_update vfs esp_driver_gpio
                       WHOLE_ARCHIVE)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-parameter
                       -Wno-unused-variable -Wno-unused-but-set-variable -Wno-sign-compare -Wno-maybe-uninitialized -Wno-format -Wno-parentheses -Wno-error)
