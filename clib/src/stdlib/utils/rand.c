#include <stdlib.h>
#include <stdint.h>

static volatile uint32_t __state = 1;

int rand(void) {
    uint32_t n = __state;
    n ^= (n << 13);
    n ^= (n >> 17);
    n ^= (n << 5);
    __state = n;
    return (int)(n & RAND_MAX);
}

void srand(unsigned int seed) {
    __state = seed;
}