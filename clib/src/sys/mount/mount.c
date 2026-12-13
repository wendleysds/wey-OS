#include <sys/mount.h>
#include <syscall.h>

int mount(const char *source, const char *target, const char *filesystemtype, unsigned long mountflag, const void *data){
    return syscall(SYS_mount, source, target, filesystemtype, mountflag, data);
}
