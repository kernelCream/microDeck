idf_component_register(SRCS "main.cpp" "sound.cpp" "music.cpp" "audio.cpp" "hw.cpp" "kbd.cpp" "lcd.cpp"
                            "../../shared/catalog.cpp" "../../shared/world.cpp" "../../shared/sim.cpp" "../../shared/ui.cpp" "../../shared/code_font.cpp"
                       INCLUDE_DIRS "." "../../shared"
                       REQUIRES esp_hw_support driver esp_driver_uart esp_driver_i2c esp_driver_i2s esp_driver_gpio esp_driver_spi esp_driver_ledc
                                nvs_flash esp_adc esp_timer esp_partition spi_flash app_update)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-function -Wno-address-of-packed-member -O2 -ffast-math)
