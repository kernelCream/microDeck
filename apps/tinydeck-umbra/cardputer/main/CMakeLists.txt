idf_component_register(SRCS "main.cpp" "game.cpp" "sound.cpp" "wire.cpp" "hw.cpp" "kbd.cpp" "lcd.cpp" "audio.cpp" "../../shared/render.cpp"
                       INCLUDE_DIRS "." "../../shared"
                       REQUIRES LovyanGFX esp_hw_support driver esp_driver_i2s esp_driver_uart esp_driver_i2c esp_driver_gpio
                                nvs_flash esp_adc esp_timer esp_partition spi_flash app_update)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-function -O2)
# the code that doesn't need speed is built small (the slot also holds the Aquarium)
set_source_files_properties(main.cpp game.cpp wire.cpp hw.cpp kbd.cpp lcd.cpp audio.cpp
    PROPERTIES COMPILE_OPTIONS "-Os")
