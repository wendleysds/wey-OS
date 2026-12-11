#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <syscall.h>

static uintptr_t __brk(uintptr_t addr) {
    return (uintptr_t)syscall(SYS_brk, (void *)addr);
}

int brk(void *addr) {
    uintptr_t target = (uintptr_t)addr;
    uintptr_t res = __brk(target);

    if (res < target) {
        errno = ENOMEM;
        return -1;
    }
    return 0;
}

void *sbrk(intptr_t increment) {
    uintptr_t old_brk = __brk(0);

    if (increment == 0) {
        return (void *)old_brk;
    }

    if ((increment > 0 && old_brk > UINTPTR_MAX - (uintptr_t)increment) ||
        (increment < 0 && old_brk < (uintptr_t)(-(increment + 1)) + 1)) {
        errno = ENOMEM;
        return (void *)-1;
    }

    uintptr_t target = old_brk + (uintptr_t)increment;
    uintptr_t new_brk = __brk(target);

    if (new_brk != target) {
        errno = ENOMEM;
        return (void *)-1;
    }

    return (void *)old_brk;
}
