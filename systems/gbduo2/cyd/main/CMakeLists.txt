set(SRCS "main.cpp" "ili9341.cpp" "video.cpp" "touch.cpp")
set(EMBED "")
if(GBD_SELFTEST)
    list(APPEND SRCS "selftest.cpp")
    set(EMBED "../../tools/qemu-bench/roms/cpu_instrs.gb" "../../tools/qemu-bench/roms/libbet.gb")
endif()
set(REQ gbcores gblink cartstore app_update esp_driver_spi esp_driver_uart esp_driver_gpio esp_driver_ledc esp_driver_i2c
        nvs_flash esp_partition esp_timer)
if(IDF_TARGET STREQUAL "esp32s3")
    list(APPEND REQ esp_driver_usb_serial_jtag)   # the CYD-S3's own USB: a log and checks (main.cpp)
endif()
idf_component_register(SRCS ${SRCS}
                       INCLUDE_DIRS "." "../../shared/video"
                       EMBED_FILES ${EMBED}
                       REQUIRES ${REQ})
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-missing-field-initializers -Wno-unused-function)
if(GBD_SELFTEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE GBD_SELFTEST=1)
endif()
