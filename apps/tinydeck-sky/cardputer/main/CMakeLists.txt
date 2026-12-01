idf_component_register(SRCS "main.cpp" "gfx.cpp" "hw.cpp" "kbd.cpp" "lcd.cpp"
                            "../../shared/sky_astro.cpp" "../../third_party/astronomy/astronomy.c"
                       INCLUDE_DIRS "." "../../shared" "../../third_party/astronomy"
                       REQUIRES LovyanGFX esp_hw_support driver esp_driver_uart esp_driver_i2c esp_driver_gpio
                                nvs_flash esp_adc esp_timer esp_partition spi_flash app_update)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-function
                       -Wno-unused-variable -Wno-unused-but-set-variable -DASTRONOMY_ENGINE_WHOLE_SECOND -Os)
