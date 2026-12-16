#include <sys/socket.h>
#include <syscall.h>

int shutdown(int sockfd, int how){
    return (int)syscall(SYS_shutdown, sockfd, how);
}
