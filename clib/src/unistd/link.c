#include <unistd.h>
#include <syscall.h>

int link(const char *oldpath, const char *newpath) {
    return syscall(SYS_link, oldpath, newpath);
}