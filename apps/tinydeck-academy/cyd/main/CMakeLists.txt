idf_component_register(SRCS "main.cpp" "ili9341.cpp" "../../shared/render.cpp"
                       INCLUDE_DIRS "." "../../shared" "../../third_party/stb"
                       EMBED_FILES "fonts/serif0.ttf" "fonts/serif1.ttf" "fonts/serif2.ttf" "fonts/serif3.ttf"
                                   "fonts/sans0.ttf" "fonts/sans1.ttf" "fonts/sans2.ttf" "fonts/sans3.ttf"
                                   "fonts/mono0.ttf" "fonts/mono1.ttf" "fonts/mono2.ttf" "fonts/mono3.ttf"
                       REQUIRES esp_driver_spi esp_driver_uart esp_driver_gpio esp_driver_ledc nvs_flash app_update esp_partition esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-missing-field-initializers -Wno-unused-function -Wno-unused-variable)
set_source_files_properties(main.cpp ili9341.cpp PROPERTIES COMPILE_OPTIONS "-Os")
if(ASK_APP)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ASK_APP=1)
endif()
