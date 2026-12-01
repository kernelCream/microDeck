idf_component_register(SRCS "main.cpp" "hw.cpp" "kbd.cpp" "lcd.cpp" "sdcard.cpp"
                            "../../shared/doc.cpp" "../../shared/layout.cpp" "../../shared/view.cpp" "../../shared/xml.cpp"
                            "../../shared/files.cpp" "../../shared/files_odt.cpp" "../../shared/files_docx.cpp" "../../shared/files_pdf.cpp"
                            "../../shared/spell.cpp" "../../shared/gfx.cpp" "../../shared/ui_font.cpp" "../../shared/app.cpp" "../../shared/ui.cpp"
                            "../../third_party/miniz/mz.c"
                       INCLUDE_DIRS "." "../../shared" "../../third_party/miniz"
                       EMBED_FILES "data/spell.bin"
                       REQUIRES esp_hw_support esp_driver_spi esp_driver_ledc driver esp_driver_uart esp_driver_i2c esp_driver_gpio esp_driver_sdspi
                                fatfs sdmmc nvs_flash esp_adc esp_timer esp_partition spi_flash app_update)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-function
                       -Wno-unused-variable -Wno-unused-but-set-variable -Os)
