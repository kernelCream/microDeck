# Flight's CYD sources, built for the CYD-C5
set(CYD ${CMAKE_CURRENT_LIST_DIR}/../../cyd/src)
idf_component_register(SRCS "c5_main.cpp" "${CYD}/main.cpp" "${CYD}/render.cpp" "${CYD}/cockpit.cpp" "${CYD}/draw2d.cpp" "${CYD}/terrain.cpp"
                       INCLUDE_DIRS "." "${CYD}" "${CMAKE_CURRENT_LIST_DIR}/../../shared"
                       REQUIRES LovyanGFX arduino_compat cyd_c5_board esp_driver_gpio app_update esp_partition nvs_flash esp_timer)
target_compile_definitions(${COMPONENT_LIB} PRIVATE CYD_C5=1 LGFX_USE_V1=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -ffast-math -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-variable
                       -Wno-unused-function -Wno-stringop-truncation)
