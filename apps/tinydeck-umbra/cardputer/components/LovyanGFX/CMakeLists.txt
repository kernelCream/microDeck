# LovyanGFX 1.2.7 (copied from the cyd-mirror PlatformIO deps), trimmed for this firmware:
# the CJK fonts (efont, IPA, ~120 MB of source) are left out of the build.
file(GLOB SRCS
     src/lgfx/utility/*.c
     src/lgfx/v1/*.cpp
     src/lgfx/v1/misc/*.cpp
     src/lgfx/v1/panel/*.cpp
     src/lgfx/v1/platforms/esp32/*.cpp
     src/lgfx/v1/platforms/esp32s3/*.cpp
     src/lgfx/v1/touch/*.cpp
     )
# Parallel RGB panels are not used here (and this version's Bus_RGB does not build on IDF 5.5).
list(FILTER SRCS EXCLUDE REGEX ".*/Bus_RGB\\.cpp$")
idf_component_register(SRCS ${SRCS}
                       INCLUDE_DIRS src
                       REQUIRES nvs_flash efuse esp_lcd driver esp_timer esp_adc)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-unused-variable -Wno-maybe-uninitialized)
