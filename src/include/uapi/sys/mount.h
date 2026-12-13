#ifndef _UAPI_SYS_MOUNT_H
#define _UAPI_SYS_MOUNT_H

#ifndef BIT
#define BIT(n) (1UL << (n))
#endif

#define MS_RDONLY      BIT(0)  /* Read only */
#define MS_NOSUID      BIT(1)  /* No setuid/setgid */
#define MS_NODEV       BIT(2)  /* No block devices */
#define MS_NOEXEC      BIT(3)  /* No executables */
#define MS_SYNC        BIT(4)  /* Synchronous writes */
#define MS_ASYNC       BIT(5)  /* Asynchronous writes */
#define MS_REMOUNT     BIT(6)  /* Remount */
#define MS_BIND        BIT(7)  /* Bind mount */
#define MS_MOVE        BIT(8)  /* Move mount */
#define MS_REC         BIT(9)  /* Recursive mount */
#define MS_UNBIND      BIT(10) /* Unbind mount */
#define MS_PRIVATE     BIT(11) /* Private mount */
#define MS_SLAVE       BIT(12) /* Slave mount */
#define MS_SHARED      BIT(13) /* Shared mount */
#define MS_RELATIME    BIT(14) /* Relative atime */
#define MS_KERNMOUNT   BIT(15) /* Kernel mount */
#define MS_I_VERSION   BIT(16) /* I_VERSION */
#define MS_STRICTATIME BIT(17) /* Strict atime */
#define MS_LAZY        BIT(18) /* Lazy mount */
#define MS_NOATIME     BIT(19) /* No atime */

// Aliases
#define MS_SYNCHRONOUS MS_SYNC

#endif /* _UAPI_SYS_MOUNT_H */