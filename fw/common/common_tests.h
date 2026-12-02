#ifndef COMMON_TESTS_H
#define COMMON_TESTS_H
/*
 * Tests shared by every bare-metal platform (Day 10).
 *
 * These tests use only the hardware abstraction layer (hal.h) and plain C,
 * so the very same source runs on QEMU and on your own SoC. Each platform's
 * main.c puts COMMON_TESTS at the start of its test table:
 *
 *   static const struct test_case tests[] = {
 *       COMMON_TESTS
 *       TEST_CASE(test_only_on_this_platform),
 *   };
 *
 * Why a header and not a separate .c file? The test framework keeps its
 * counters in `static` variables inside test.h. Every .c file that includes
 * test.h gets its own private copy, so tests compiled in another .c file would
 * count their checks in a different copy. Keeping the whole program in one
 * translation unit (one .c file plus headers) avoids that.
 *
 * Requirements on the platform: hal.h, the linker symbols _bss_start and
 * _bss_end, and a startup file that zeroes the memory between them.
 */
#include <stdint.h>
#include "test.h"
#include "rand.h"

#define CT_SCRATCH_WORDS 64
static uint32_t ct_scratch[CT_SCRATCH_WORDS] __attribute__((aligned(4)));

/* Linker symbols (defined in each platform's linker.ld). */
extern char _bss_start[], _bss_end[];

/* Small variables: the RISC-V compiler places variables of 8 bytes or less in
 * the "small data" sections .sdata (initialised) and .sbss (zero). volatile
 * stops the compiler from replacing them with constants. */
static volatile uint32_t ct_small_zero;
static volatile uint32_t ct_small_init = 0x1234ABCDu;
static volatile uint32_t ct_big_zero[64];          /* larger: goes to .bss */

static void test_framework_sanity(void) {
    CHECK(1 + 1 == 2);
    CHECK_EQ(0x10 << 2, 0x40);
}

static void test_ram_pattern(void) {
    for (uint32_t i = 0; i < CT_SCRATCH_WORDS; i++) ct_scratch[i] = 0xA5A50000u + i;
    for (uint32_t i = 0; i < CT_SCRATCH_WORDS; i++) CHECK_EQ(ct_scratch[i], 0xA5A50000u + i);
}

static void test_byte_halfword_access(void) {
    volatile uint32_t *w = (volatile uint32_t *)ct_scratch;
    *w = 0;
    *(volatile uint8_t  *)w       = 0x12;
    *((volatile uint8_t *)w + 1)  = 0x34;
    *((volatile uint16_t *)w + 1) = 0xBEEF;
    CHECK_EQ(*w, 0xBEEF3412u);                       /* little-endian byte order */
    CHECK_EQ(*((volatile uint8_t *)w + 2), 0xEF);
}

/* Every zero-initialised variable, small or large, must lie inside the range
 * that startup.S clears, and must read as zero. */
static void test_bss_covers_small_data(void) {
    uintptr_t lo = (uintptr_t)_bss_start, hi = (uintptr_t)_bss_end;
    uintptr_t small = (uintptr_t)&ct_small_zero, big = (uintptr_t)&ct_big_zero[0];
    CHECK(small >= lo && small < hi);                /* fails if .sbss is missing */
    CHECK(big >= lo && big < hi);
    CHECK_EQ(ct_small_zero, 0);
    CHECK_EQ(ct_big_zero[63], 0);
    CHECK_EQ(ct_small_init, 0x1234ABCDu);            /* .sdata keeps its value */
}

/* The generator must give the same numbers on every platform, or a seed that
 * fails on one platform could not be replayed on another. The expected
 * values were computed independently in Python. */
static void test_rand_reproducible(void) {
    rand_seed(1);
    CHECK_EQ(rand_u32(), 0x00042021u);
    CHECK_EQ(rand_u32(), 0x04080601u);
    CHECK_EQ(rand_u32(), 0x9DCCA8C5u);
    rand_seed(0);                                    /* 0 is replaced, never stuck */
    CHECK(rand_u32() != 0);
    for (uint32_t i = 0; i < 100; i++) {
        uint32_t v = rand_range(3, 9);
        CHECK(v >= 3 && v <= 9);
    }
}

#define COMMON_TESTS \
    TEST_CASE(test_framework_sanity), \
    TEST_CASE(test_ram_pattern), \
    TEST_CASE(test_byte_halfword_access), \
    TEST_CASE(test_bss_covers_small_data), \
    TEST_CASE(test_rand_reproducible),

#endif
