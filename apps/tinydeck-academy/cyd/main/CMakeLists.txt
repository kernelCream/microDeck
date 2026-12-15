# the panel: ili9341.cpp on the classic CYD; on the CYD-S3, the shared driver in Home's boards/ (same lcd:: names)
if(IDF_TARGET STREQUAL "esp32s3")
    set(LCD "../../../../home/tinydeck-home/boards/cyd_s3_idf.cpp")
    set(BOARD_INC "../../../../home/tinydeck-home/boards")
    set(BOARD_REQ esp_driver_i2c)
else()
    set(LCD "ili9341.cpp")
    set(BOARD_INC "")
    set(BOARD_REQ "")
endif()
idf_component_register(SRCS "main.cpp" "${LCD}" "../../shared/render.cpp"
                       INCLUDE_DIRS "." "../../shared" "../../third_party/stb" ${BOARD_INC}
                       EMBED_FILES "fonts/serif0.ttf" "fonts/serif1.ttf" "fonts/serif2.ttf" "fonts/serif3.ttf"
                                   "fonts/sans0.ttf" "fonts/sans1.ttf" "fonts/sans2.ttf" "fonts/sans3.ttf"
                                   "fonts/mono0.ttf" "fonts/mono1.ttf" "fonts/mono2.ttf" "fonts/mono3.ttf"
                       REQUIRES esp_driver_spi esp_driver_uart esp_driver_gpio esp_driver_ledc nvs_flash app_update esp_partition esp_timer ${BOARD_REQ})
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-missing-field-initializers -Wno-unused-function -Wno-unused-variable)
if(IDF_TARGET STREQUAL "esp32s3")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CYD_S3=1)
    set_source_files_properties(main.cpp PROPERTIES COMPILE_OPTIONS "-Os")
else()
    set_source_files_properties(main.cpp ili9341.cpp PROPERTIES COMPILE_OPTIONS "-Os")
endif()
