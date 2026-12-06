#ifndef _CLIB_SYS_IOCTL_H
#define _CLIB_SYS_IOCTL_H

#include_next <sys/ioctl.h>
#include <sys/ioctls.h>

int ioctl(int fd, unsigned long op, ...);

#endif /* _CLIB_SYS_IOCTL_H */