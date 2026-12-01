file(GLOB SRCS "*.cpp")
idf_component_register(SRCS ${SRCS} "../../shared/levels.cpp" "../../shared/phys.cpp" "../../shared/game.cpp" "../../shared/pack.cpp"
                            "../../shared/dash.cpp" "../../shared/carart.cpp" "../../shared/ui.cpp"
                       INCLUDE_DIRS "." "../../shared"
                       REQUIRES LovyanGFX driver esp_driver_i2s esp_driver_uart esp_driver_i2c
                                nvs_flash esp_adc esp_timer esp_partition spi_flash app_update esp_driver_gpio)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -O2 -ffast-math)
