#ifndef RAND_H
#define RAND_H
/*
 * Small, deterministic pseudo-random number generator for tests (xorshift32).
 *
 * The same seed always gives the same sequence on every platform, so a
 * failure found with  make soc-sim SEED=1234  can be replayed exactly.
 * TEST_SEED comes from the Makefile (SEED ?= 1).
 */
#include <stdint.h>

#ifndef TEST_SEED
#define TEST_SEED 1u
#endif

static uint32_t rand_state = 1;

/* xorshift32 must never hold 0 (it would stay 0 forever), so 0 is replaced. */
static inline void rand_seed(uint32_t seed) {
    rand_state = seed ? seed : 0x2545F491u;
}

static inline uint32_t rand_u32(void) {
    uint32_t x = rand_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rand_state = x;
    return x;
}

/* Uniform in [lo, hi], both inclusive. The small modulo bias does not matter
 * for tests. Requires hi - lo + 1 to fit in 32 bits. */
static inline uint32_t rand_range(uint32_t lo, uint32_t hi) {
    return lo + rand_u32() % (hi - lo + 1u);
}
#endif
