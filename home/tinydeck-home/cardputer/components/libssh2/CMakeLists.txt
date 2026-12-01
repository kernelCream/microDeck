# libssh2 1.11.1 (BSD licence) for the SSH client, on mbedTLS.
set(S libssh2/src)
idf_component_register(SRCS ${S}/agent.c ${S}/bcrypt_pbkdf.c ${S}/blowfish.c ${S}/chacha.c ${S}/channel.c ${S}/cipher-chachapoly.c
                            ${S}/comp.c ${S}/crypt.c ${S}/crypto.c ${S}/global.c ${S}/hostkey.c ${S}/keepalive.c ${S}/kex.c
                            ${S}/knownhost.c ${S}/mac.c ${S}/misc.c ${S}/packet.c ${S}/pem.c ${S}/poly1305.c ${S}/publickey.c
                            ${S}/scp.c ${S}/session.c ${S}/sftp.c ${S}/transport.c ${S}/userauth.c ${S}/userauth_kbd_packet.c ${S}/version.c
                       INCLUDE_DIRS libssh2/include
                       PRIV_INCLUDE_DIRS port
                       REQUIRES mbedtls lwip)
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_CONFIG_H LIBSSH2_MBEDTLS)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-variable -Wno-unused-function -Wno-maybe-uninitialized -Wno-char-subscripts -Wno-format -Wno-implicit-function-declaration -Wno-error)
