#ifndef _UAPI_UTIME_H
#define _UAPI_UTIME_H

#include <sys/types.h>

struct utimbuf {
    time_t actime;
    time_t modtime;
};

#endif