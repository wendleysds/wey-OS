#ifndef _CLIB_SYS_MOUNT_H
#define _CLIB_SYS_MOUNT_H

#include_next <sys/mount.h>

/**
 * @brief Mount filesystem.
 * 
 * @param source Path to the file or block device to mount.
 * @param target The directory to mount the filesystem on.
 * @param filesystemtype The type of filesystem to mount.
 * @param mountflag Flags to control the mount operation.
 * @param data Data to pass to the filesystem driver.
 * @return int 0 on success, -1 on failure.
 */
int mount(const char *source, const char *target, const char *filesystemtype, unsigned long mountflag, const void *data);

/**
 * @brief Unmount a mounted filesystem.
 * 
 * @param target The directory to unmount the filesystem from.
 * @return int 0 on success, -1 on failure.
 */ 
int umount(const char *target);

#endif /* _CLIB_SYS_MOUNT_H */