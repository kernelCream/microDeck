/* libssh2 on ESP-IDF (lwIP sockets, newlib, mbedTLS) */
#define HAVE_UNISTD_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STDLIB_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_IOCTL_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_ARPA_INET_H 1
#define HAVE_NETINET_IN_H 1
#define HAVE_O_NONBLOCK 1
#define HAVE_SELECT 1
#define HAVE_SNPRINTF 1
#define HAVE_STRTOLL 1
#define HAVE_GETTIMEOFDAY 1
#define HAVE_LONGLONG 1
#define LIBSSH2_MBEDTLS 1
#define LIBSSH2_DH_GEX_NEW 1
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>
