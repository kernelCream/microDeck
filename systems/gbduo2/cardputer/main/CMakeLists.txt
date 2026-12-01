file(GLOB SRCS "*.cpp")
idf_component_register(SRCS ${SRCS}
                       INCLUDE_DIRS "."
                       REQUIRES LovyanGFX gbcores gblink cartstore app_update driver esp_driver_i2s esp_driver_uart esp_driver_i2c esp_driver_sdspi
                                fatfs sdmmc nvs_flash esp_partition esp_adc esp_timer esp_rom spi_flash)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation)
