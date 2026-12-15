#include <unistd.h>
#include <syscall.h>

int symlink(const char *oldpath, const char *newpath) {
    return syscall(SYS_symlink, oldpath, newpath);
}
