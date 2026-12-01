idf_component_register(SRCS "bench.cpp" INCLUDE_DIRS "." "../../../shared/video" REQUIRES gbcores esp_timer
    EMBED_FILES "../roms/ucity.gbc" "../roms/cpu_instrs.gb" "../roms/cgb-acid2.gbc" "../roms/dmg-acid2.gb" "../roms/libbet.gb")
