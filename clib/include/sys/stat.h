#ifndef _CLIB_SYS_STAT_H
#define _CLIB_SYS_STAT_H

#include_next <sys/stat.h>

#define st_atime  st_atim.tv_sec
#define st_mtime  st_mtim.tv_sec
#define st_ctime  st_ctim.tv_sec

/**
 * @brief Get file attributes
 * @param pathname Path to the file
 * @param statbuf Pointer to the stat structure
 * @return 0 on success, -1 on error
 */
int stat(const char *restrict pathname, struct stat *restrict statbuf);

/**
 * @brief Get file or a link attributes
 * @param pathname Path to the file
 * @param statbuf Pointer to the stat structure
 * @return 0 on success, -1 on error
 */
int lstat(const char *restrict pathname, struct stat *restrict statbuf);

/**
 * @brief Make directory
 * @param pathname Path to the directory
 * @param mode Mode of the directory
 * @return 0 on success, -1 on error
 */
int mkdir(const char *pathname, mode_t mode);

#endif /* SYS_STAT_H */