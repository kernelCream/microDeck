# Core 1: the keyboard, card, sound, sensors and second radio, behind shared/io_service. gfx and the fonts are only for
# what its screen says while Core 2 isn't there.
if(NOT CMAKE_BUILD_EARLY_EXPANSION)   # a build looks for new files by itself (IDF's first pass can't have it)
    set(WATCH CONFIGURE_DEPENDS)
endif()
file(GLOB MAIN_SRCS ${WATCH} "*.cpp")
if(DEFINED ENV{TANDEM_QEMU})   # for the emulator (tools/qemu)
    list(FILTER MAIN_SRCS EXCLUDE REGEX "/(hw|lcd|card|radio)\\.cpp$")
    list(APPEND MAIN_SRCS "../../tools/qemu/hw_qemu.cpp")
endif()
file(GLOB GROOVE ${WATCH} "../../shared/groove/*.cpp")
idf_component_register(SRCS ${MAIN_SRCS} ${GROOVE} "../../shared/io_service.cpp" "../../os/ui/gfx.cpp" "../../os/ui/assets.cpp"
                       INCLUDE_DIRS "." "../../shared" "../../shared/groove" "../../os/ui"
                       REQUIRES driver esp_driver_i2s esp_driver_uart esp_driver_i2c esp_driver_spi esp_driver_sdspi esp_driver_ledc esp_driver_gpio
                                esp_driver_usb_serial_jtag fatfs sdmmc nvs_flash esp_adc esp_timer esp_wifi esp_event esp_netif app_update
                                esp_partition esp_pm esp_ringbuf)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Wno-error=maybe-uninitialized)
