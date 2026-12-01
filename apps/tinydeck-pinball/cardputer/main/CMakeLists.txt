file(GLOB SRCS "*.cpp")
idf_component_register(SRCS ${SRCS}
                       INCLUDE_DIRS "." "../../shared"
                       REQUIRES app_update esp_partition LovyanGFX driver esp_driver_i2s esp_driver_uart esp_driver_i2c
                                nvs_flash esp_adc esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -O2 -ffast-math)
