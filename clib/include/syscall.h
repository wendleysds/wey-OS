#ifndef _CLIB_SYSCALL_H
#define _CLIB_SYSCALL_H

#define SYS_exit 1
#define SYS_read 2
#define SYS_write 3
#define SYS_open 4
#define SYS_close 5
#define SYS_lseek 6
#define SYS_execve 7
#define SYS_fork 8
#define SYS_waitpid 9
#define SYS_getpid 10
#define SYS_brk 11
#define SYS_mmap 12
#define SYS_munmap 13
#define SYS_getdents 14
#define SYS_chdir 15
#define SYS_getcwd 16
#define SYS_unlink 17
#define SYS_mkdir 18
#define SYS_rmdir 19
#define SYS_ioctl 20
#define SYS_reboot 21
#define SYS_clone 22
#define SYS_mount 23
#define SYS_umount 24
#define SYS_posix_spawn 25
#define SYS_dup 26
#define SYS_clock_gettime 27
#define SYS_clock_getres 28
#define SYS_clock_settime 29
#define SYS_nanosleep 30
#define SYS_dup2 31
#define SYS_rename 32
#define SYS_sigaction 33
#define SYS_sigreturn 34
#define SYS_kill 35
#define SYS_setpgid 36
#define SYS_getpgid 37
#define SYS_setsid 38
#define SYS_getsid 39
#define SYS_truncate 40
#define SYS_ftruncate 41
#define SYS_pipe 42
#define SYS_pipe2 43
#define SYS_socket 44
#define SYS_bind 45
#define SYS_connect 46
#define SYS_listen 47
#define SYS_accept 48
#define SYS_socketpair 49
#define SYS_shutdown 50
#define SYS_send 51
#define SYS_recv 52
#define SYS_fcntl 53
#define SYS_stat 54
#define SYS_link 55
#define SYS_access 56
#define SYS_utime 57
#define SYS_symlink 58
#define SYS_readlink 59
#define SYS_lstat 60
#define SYS_sigprocmask 61

#define syscall(no, ...) do_syscall(no, ##__VA_ARGS__)

extern long __attribute__((regparm(0))) do_syscall(long no, ...);

#endif