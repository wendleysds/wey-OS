#include <sys/stat.h>
#include <syscall.h>

int lstat(const char *restrict pathname, struct stat *restrict statbuf){
    return syscall(SYS_lstat, pathname, statbuf);
}