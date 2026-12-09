#include <unistd.h>
#include <stddef.h>
#include <syscall.h>

int execve(const char *filename, char *const argv[], char *const envp[]) {
    static char *const empty[] = { NULL };
    if(!argv) argv = empty;
    if(!envp) envp = empty;

    return syscall(SYS_execve, filename, argv, envp);
}
