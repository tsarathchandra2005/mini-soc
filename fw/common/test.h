#ifndef TEST_H
#define TEST_H
/*
 * Minimal test framework shared by every platform (QEMU, the SoC, the host).
 *
 * The platform's hal.h (the hardware abstraction layer) must provide:
 *   uart_putc(char)  send one character
 *   sim_exit(int)    end the run: 0 = pass, anything else = fail
 * Everything else (uart_puts, uart_putdec, uart_puthex) comes from print.h.
 *
 * Usage:
 *   static const struct test_case tests[] = {
 *       TEST_CASE(test_a),
 *       TEST_CASE(test_b),
 *   };
 *   int rc = test_run(tests, TEST_COUNT(tests), TEST_FILTER);
 *
 * TEST_FILTER is a comma-separated list of name fragments chosen at build
 * time (make run TEST=dma,uart). An empty filter selects every test.
 */
#include <hal.h>
#include "print.h"

#ifndef TEST_FILTER
#define TEST_FILTER ""
#endif

typedef void (*test_fn_t)(void);

struct test_case {
    const char *name;
    test_fn_t   fn;
};

#define TEST_CASE(fn)    { #fn, fn }
#define TEST_COUNT(arr)  ((uint32_t)(sizeof(arr) / sizeof((arr)[0])))

static uint32_t t_checks, t_failed_checks;
static uint32_t t_tests_run, t_tests_failed;

#define CHECK(cond) do { \
    t_checks++; \
    if (!(cond)) { \
        t_failed_checks++; \
        uart_puts("    FAIL: " #cond "  ("); \
        uart_puts(__FILE__); uart_putc(':'); uart_putdec(__LINE__); \
        uart_puts(")\n"); \
    } } while (0)

#define CHECK_EQ(a, b) do { \
    uint32_t _a = (uint32_t)(a), _b = (uint32_t)(b); \
    t_checks++; \
    if (_a != _b) { \
        t_failed_checks++; \
        uart_puts("    FAIL: " #a " == " #b "  got "); uart_puthex(_a); \
        uart_puts(" expected "); uart_puthex(_b); \
        uart_puts("  ("); uart_puts(__FILE__); uart_putc(':'); \
        uart_putdec(__LINE__); uart_puts(")\n"); \
    } } while (0)

/* 1 if `name` contains the first `len` characters of `pat`.
 * An empty pattern (len == 0) matches every name. */
static inline int t_contains(const char *name, const char *pat, uint32_t len) {
    if (len == 0) return 1;
    for (; *name; name++) {
        uint32_t i = 0;
        while (i < len && name[i] != '\0' && name[i] == pat[i]) i++;
        if (i == len) return 1;
    }
    return 0;
}

/* 1 if `name` is selected by `filter`, a comma-separated list of fragments.
 * An empty filter selects everything; empty fragments match nothing. */
static inline int t_selected(const char *name, const char *filter) {
    if (filter == 0 || *filter == '\0') return 1;
    const char *p = filter;
    for (;;) {
        const char *start = p;
        while (*p != '\0' && *p != ',') p++;
        uint32_t len = (uint32_t)(p - start);
        if (len != 0 && t_contains(name, start, len)) return 1;
        if (*p == '\0') return 0;
        p++;                                   /* skip the comma */
    }
}

/* Run every selected test. Returns 0 only if at least one test ran and
 * none failed. A test that executes no checks counts as a failure. */
static inline int test_run(const struct test_case *tests, uint32_t count,
                           const char *filter) {
    uart_puts("[======] "); uart_putdec(count); uart_puts(" tests registered");
    if (filter != 0 && *filter != '\0') {
        uart_puts(", filter \""); uart_puts(filter); uart_puts("\"");
    }
    uart_putc('\n');

    for (uint32_t i = 0; i < count; i++) {
        if (!t_selected(tests[i].name, filter)) continue;
        uint32_t failed_before = t_failed_checks;
        uint32_t checks_before = t_checks;
        t_tests_run++;
        uart_puts("[ RUN  ] "); uart_puts(tests[i].name); uart_putc('\n');
        tests[i].fn();
        if (t_failed_checks != failed_before) {
            t_tests_failed++;
            uart_puts("[ FAIL ] "); uart_puts(tests[i].name); uart_putc('\n');
        } else if (t_checks == checks_before) {
            t_tests_failed++;
            uart_puts("[ FAIL ] "); uart_puts(tests[i].name);
            uart_puts(" (no checks)\n");
        } else {
            uart_puts("[  OK  ] "); uart_puts(tests[i].name); uart_putc('\n');
        }
    }

    uart_puts("[======] "); uart_putdec(t_tests_run); uart_puts(" run, ");
    uart_putdec(t_tests_failed); uart_puts(" failed  (checks: ");
    uart_putdec(t_checks); uart_puts(", failed: ");
    uart_putdec(t_failed_checks); uart_puts(")\n");

    if (t_tests_run == 0) {
        uart_puts("RESULT: FAIL (no tests matched the filter)\n");
        return 1;
    }
    uart_puts(t_tests_failed ? "RESULT: FAIL\n" : "RESULT: PASS\n");
    return t_tests_failed ? 1 : 0;
}
#endif
