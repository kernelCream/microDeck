# the CYD's sources, built for the CYD-C5
set(CYD ${CMAKE_CURRENT_LIST_DIR}/../../cyd/src)
idf_component_register(SRCS "c5_main.cpp" "${CYD}/main.cpp" "${CYD}/radio.cpp" "${CYD}/sys_cyd.cpp" "${CYD}/vt_impl.cpp"
                       INCLUDE_DIRS "." "${CYD}" "${CMAKE_CURRENT_LIST_DIR}/../../shared"
                       REQUIRES LovyanGFX arduino_compat cyd_c5_board esp_driver_i2c esp_driver_gpio app_update esp_partition spi_flash nvs_flash
                                esp_wifi esp_timer bootloader_support)
target_compile_definitions(${COMPONENT_LIB} PRIVATE CYD_C5=1 LGFX_USE_V1=1 SDF_MASKS_IN_PSRAM=1 SDF_CACHE_N=320 "SDF_CACHE_BYTES=(512*1024)")
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -ffast-math -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-variable
                       -Wno-unused-function -Wno-stringop-truncation)
