#include <utime.h>
#include <syscall.h>

int utime(const char *filename, const struct utimbuf *times){
	return syscall(SYS_utime, filename, times);
}