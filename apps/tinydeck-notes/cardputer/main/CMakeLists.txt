idf_component_register(SRCS "main.cpp" "store.cpp" "hw.cpp" "kbd.cpp" "lcd.cpp" "sdcard.cpp"
                       INCLUDE_DIRS "." "../../shared"
                       REQUIRES LovyanGFX driver esp_driver_uart esp_driver_i2c esp_driver_gpio esp_driver_sdspi fatfs sdmmc
                                nvs_flash esp_adc esp_timer esp_partition spi_flash app_update)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-function -O2)
