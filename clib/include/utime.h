#ifndef _CLIB_UTIME_H
#define _CLIB_UTIME_H

#include_next <utime.h>

/** 
 * @brief change access and modification times of file
 * 
 * @param filename path to file
 * @param times times to set (NULL for current time)
 * @return 0 on success, -1 on failure
 */
int utime(const char *filename, const struct utimbuf *times);

#endif  