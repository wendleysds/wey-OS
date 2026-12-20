#include <unistd.h>
#include <time.h>

unsigned int sleep(unsigned int seconds) {
    struct timespec duration;
    duration.tv_sec = seconds;
    duration.tv_nsec = 0;
    
    struct timespec rem = {0};
    nanosleep(&duration, &rem);

    if (rem.tv_sec > 0 || rem.tv_nsec > 0) {
        return (unsigned int)rem.tv_sec;
    }

    return 0;
}