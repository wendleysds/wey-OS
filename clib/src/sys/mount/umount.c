#include <sys/mount.h>
#include <syscall.h>

int umount(const char *target){
    return syscall(SYS_umount, target, 0);
}
