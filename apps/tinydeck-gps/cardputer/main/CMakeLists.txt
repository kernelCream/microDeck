idf_component_register(SRCS "main.cpp" "hw.cpp" "imu.cpp" "kbd.cpp" "lcd.cpp"
                       INCLUDE_DIRS "." "../../shared"
                       REQUIRES LovyanGFX driver esp_driver_uart esp_driver_i2c esp_driver_gpio
                                esp_adc esp_timer esp_partition app_update nvs_flash)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-function -O2)
