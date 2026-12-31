# SSH for the terminal's ssh, scp and sftp: third_party/libssh2 (made by tools/mklibssh2.sh). The commands are in os/ssh.
set(L "../../../third_party/libssh2")
file(GLOB SRCS "${L}/src/*.c")
idf_component_register(SRCS ${SRCS} INCLUDE_DIRS "${L}/include" "${L}/src" REQUIRES mbedtls lwip)
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_CONFIG_H)
target_compile_options(${COMPONENT_LIB} PRIVATE -w -Wno-error)
set_source_files_properties("${L}/src/monocypher.c" "${L}/src/ssh2_bcrypt_pbkdf.c" "${L}/src/ssh2_blowfish.c" PROPERTIES COMPILE_OPTIONS "-O2")
