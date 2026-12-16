#ifndef _UAPI_SYS_SOCKET_H
#define _UAPI_SYS_SOCKET_H

#include <sys/types.h>

#define PF_UNIX       1
#define PF_INET       2
#define PF_INET6      3

#define AF_UNIX       PF_UNIX
#define AF_INET       PF_INET
#define AF_INET6      PF_INET6

#define SOCK_STREAM   1
#define SOCK_DGRAM    2
#define SOCK_RAW      3

#define SOCK_NONBLOCK 0x00000800
#define SOCK_CLOEXEC  0x00080000

#define SOL_SOCKET    1
#define SOL_TCP       2
#define SOL_UDP       3

#define SHUT_RD       0
#define SHUT_WR       1
#define SHUT_RDWR     2

#endif