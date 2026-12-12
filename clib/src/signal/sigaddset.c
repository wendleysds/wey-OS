#include <signal.h>

int sigaddset(sigset_t *set, int signum) {
    if (!set) {
        return -1;
    }

    *set |= (1U << ((signum) - 1));
    return 0;
}