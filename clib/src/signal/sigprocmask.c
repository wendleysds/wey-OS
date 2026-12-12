#include <signal.h>
#include <syscall.h>

int sigprocmask(int how, const sigset_t *restrict set, sigset_t *restrict oldset) {
    return syscall(SYS_sigprocmask, how, set, oldset);
}
