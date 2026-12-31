# Core 2: the whole system in os/, over the drivers here.
if(NOT CMAKE_BUILD_EARLY_EXPANSION)   # a build looks for new files by itself (IDF's first pass can't have it)
    set(WATCH CONFIGURE_DEPENDS)
endif()
file(GLOB MAIN_SRCS ${WATCH} "*.cpp")
if(DEFINED ENV{TANDEM_QEMU})   # for the emulator (tools/qemu): what it has no parts for is replaced
    list(FILTER MAIN_SRCS EXCLUDE REGEX "/(panel|touch|usb)\\.cpp$")
    list(APPEND MAIN_SRCS "../../tools/qemu/board_qemu.cpp")
endif()
file(GLOB OS_SRCS ${WATCH} "../../os/kernel/*.cpp" "../../os/kernel/shell/*.cpp" "../../os/kernel/cmds/*.cpp" "../../os/net/*.cpp" "../../os/python/*.cpp" "../../os/ssh/*.cpp")
file(GLOB UI_SRCS ${WATCH} "../../os/ui/*.cpp" "../../os/apps/*.cpp")
idf_component_register(SRCS ${MAIN_SRCS} ${OS_SRCS} ${UI_SRCS}
                       INCLUDE_DIRS "." "../../os/kernel" "../../os/net" "../../os/ui" "../../os/apps" "../../shared"
                       REQUIRES littlefs driver esp_driver_uart esp_driver_i2c esp_driver_spi esp_driver_ledc esp_driver_gpio esp_driver_usb_serial_jtag
                                esp_driver_tsens nvs_flash esp_timer esp_wifi esp_netif esp_event lwip mbedtls esp_partition spi_flash esp_psram
                                bootloader_support app_update vfs esp_mm json python libssh2
                       WHOLE_ARCHIVE)
target_compile_options(${COMPONENT_LIB} PRIVATE -mno-target-align -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-parameter -Wno-unused-variable
                       -Wno-unused-but-set-variable -Wno-sign-compare -Wno-maybe-uninitialized -Wno-format -Wno-parentheses -Wno-error)
if(DEFINED ENV{TANDEM_QEMU})
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TANDEM_QEMU=1)
endif()
# what draws is built for speed
set_source_files_properties("../../os/ui/gfx.cpp" "../../os/ui/shell.cpp" "../../os/ui/wm.cpp" "../../os/ui/vt.cpp" "../../os/ui/wall.cpp" "../../os/ui/tour.cpp" "../../os/apps/maps_draw.cpp" "../../os/apps/app_maps.cpp" "../../os/apps/app_level.cpp"
    "../../os/apps/app_rally.cpp" "../../os/apps/rally_scene.cpp" "../../os/apps/rally_render.cpp" "../../os/apps/rally_car.cpp" "../../os/apps/rally_stage.cpp" "../../os/apps/rally_race.cpp" "../../os/apps/rally_sound.cpp" "panel.cpp" PROPERTIES COMPILE_OPTIONS "-O2")
file(GLOB XRAY_SRCS "../../os/apps/xray_*.cpp")
set_source_files_properties(${XRAY_SRCS} PROPERTIES COMPILE_OPTIONS "-O2;-fno-math-errno")
file(GLOB RALLY_SRCS "../../os/apps/rally_*.cpp")   # no NaNs there: the smaller and the larger of two are an instruction or two, not a call
set_source_files_properties(${RALLY_SRCS} PROPERTIES COMPILE_OPTIONS "-O2;-ffinite-math-only;-fno-signed-zeros;-fno-math-errno")
