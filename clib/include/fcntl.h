#ifndef _CLIB_FCNTL_H
#define _CLIB_FCNTL_H

#include <bits/fcntl.h>
#include <sys/types.h>

/**
 * @brief Creates a new file or truncates an existing file.
 * 
 * @param pathname The path to the file to create or truncate.
 * @param mode The mode to create the file with.
 * @return The file descriptor of the created file, or -1 if an error occurred.
 */
int creat(const char *pathname, mode_t mode);

/**
 * @brief Opens a file.
 * 
 * @param pathname The path to the file to open.
 * @param flags The flags to open the file with.
 * @param ... The mode to open the file with. (optional)
 * @return The file descriptor of the opened file, or -1 if an error occurred.
 */
int open(const char *pathname, int flags, ... /* umode_t mode */);

#endif