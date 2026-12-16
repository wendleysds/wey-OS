#ifndef _CLIB_SYS_SOCKET_H
#define _CLIB_SYS_SOCKET_H

#include_next <sys/socket.h>

/** 
 * @brief Creates a pair of connected sockets.
 * 
 * @param domain 
 * @param type 
 * @param protocol 
 * @param sv 
 * @return 
 */
int socketpair(int domain, int type, int protocol, int sv[2]);

/** 
 * @brief Shuts down one or both halves of a connection.
 * 
 * @param sockfd 
 * @param how 
 * @return 
 */
int shutdown(int sockfd, int how);


#endif /* _CLIB_SYS_SOCKET_H*/