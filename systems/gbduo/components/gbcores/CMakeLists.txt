idf_component_register(SRCS "gb_dmg.c" "gb_cgb.c" "apu.c" "minigb_apu.c"
                       INCLUDE_DIRS "."
                       LDFRAGMENTS "linker.lf")
# The vendored cores follow their own warning budget.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-but-set-variable -Wno-implicit-fallthrough
    -Wno-unused-parameter -Wno-type-limits -Wno-unused-function -Wno-unused-variable -Wno-maybe-uninitialized)
# ESP-IDF turns jump tables off everywhere (a table in flash breaks code run with the cache off). These
# files never run with the cache off, and the opcode switch is the hottest code in the firmware.
target_compile_options(${COMPONENT_LIB} PRIVATE -fjump-tables -ftree-switch-conversion)
target_compile_definitions(${COMPONENT_LIB} PRIVATE MINIGB_APU_AUDIO_FORMAT_S16SYS=1)
