file(GLOB SRCS "*.cpp")
idf_component_register(SRCS ${SRCS}
                       INCLUDE_DIRS "."
                       REQUIRES LovyanGFX driver esp_driver_i2c esp_driver_ledc esp_driver_gpio esp_driver_usb_serial_jtag
                                esp_driver_spi nvs_flash esp_timer esp_partition spi_flash vfs)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -O2 -ffast-math)
