file(GLOB LUA_SRC ../../third_party/lua/*.c)
list(FILTER LUA_SRC EXCLUDE REGEX ".*/(lua|luac|linit|loslib|liolib|loadlib|ldblib)\\.c$")
idf_component_register(SRCS "main.cpp" "gfx.cpp" "ws.cpp" "luart.cpp" "audio.cpp" "sdcard.cpp" "hw.cpp" "kbd.cpp" "lcd.cpp"
                            "../../shared/editor.cpp" "../../shared/view_build.cpp" "../../shared/layout.cpp" "../../shared/code_font.cpp" ${LUA_SRC}
                       INCLUDE_DIRS "." "../../shared" "../../third_party/lua"
                       REQUIRES esp_hw_support esp_driver_spi esp_driver_ledc driver esp_driver_uart esp_driver_i2c esp_driver_i2s esp_driver_gpio esp_driver_sdspi
                                fatfs sdmmc nvs_flash esp_adc esp_timer esp_partition spi_flash app_update)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-function
                       -Wno-unused-variable -Wno-unused-but-set-variable -DLUA_32BITS=1 -Os)
