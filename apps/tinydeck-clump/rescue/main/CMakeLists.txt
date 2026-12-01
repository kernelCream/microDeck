idf_component_register(SRCS "rescue.cpp" "../../cardputer/main/lcd.cpp" "../../cardputer/main/hw.cpp" "../../shared/ui.cpp" "../../shared/code_font.cpp"
                       INCLUDE_DIRS "." "../../cardputer/main" "../../shared"
                       REQUIRES esp_hw_support driver esp_driver_uart esp_driver_i2c esp_driver_gpio esp_driver_spi esp_driver_ledc esp_adc esp_timer esp_partition app_update nvs_flash)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-unused-function -O2)
