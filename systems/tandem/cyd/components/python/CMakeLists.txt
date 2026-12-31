# MicroPython for the terminal's python: third_party/micropython (made by tools/mkpython.sh) and modtandem.c, its own side
# of the bridge. The other side is os/python/python.cpp, with the rest of the system.
set(MP "../../../third_party/micropython")
file(GLOB SRCS "${MP}/py/*.c" "${MP}/extmod/*.c" "${MP}/shared/*/*.c" "${MP}/frozen_content.c")
idf_component_register(SRCS ${SRCS} "${MP}/lib/uzlib/crc32.c" "../../../os/python/modtandem.c"
                       INCLUDE_DIRS "../../../os/python"
                       PRIV_INCLUDE_DIRS "${MP}")
target_compile_options(${COMPONENT_LIB} PRIVATE -w -Wno-error)
# what a script spends its time in is built for speed
foreach(f vm gc map qstr obj objtype objfun objclosure objgenerator objlist runtime bc malloc mpz objint objint_mpz objfloat)
    set_source_files_properties("${MP}/py/${f}.c" PROPERTIES COMPILE_OPTIONS "-O2")
endforeach()
