idf_component_register(SRCS "main.cpp" "ili9341.cpp" "../../shared/view_render.cpp" "../../shared/layout.cpp" "../../shared/code_font.cpp"
                       INCLUDE_DIRS "." "../../shared"
                       REQUIRES esp_driver_spi esp_driver_uart esp_driver_gpio esp_driver_ledc esp_driver_i2c nvs_flash app_update esp_partition esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-missing-field-initializers -Wno-unused-function)
set_source_files_properties(main.cpp ili9341.cpp PROPERTIES COMPILE_OPTIONS "-Os")
