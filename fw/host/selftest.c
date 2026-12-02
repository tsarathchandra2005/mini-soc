/* Self-test of the test framework, built for the host.
 * Built normally, every test must pass. Built with -DSELFTEST_FAILING it also
 * contains two tests that must fail, which tools/test_framework.py checks. */
#include <hal.h>
#include <test.h>

static void test_checks_pass(void) {
    CHECK(1);
    CHECK_EQ(2 + 2, 4);
}

static void test_contains(void) {
    CHECK(t_contains("test_dma_copy", "dma", 3));
    CHECK(!t_contains("test_dma_copy", "uart", 4));
    CHECK(t_contains("abc", "", 0));              /* empty pattern matches */
    CHECK(!t_contains("ab", "abc", 3));           /* pattern longer than name */
    CHECK(t_contains("abc", "abc", 3));           /* whole name */
    CHECK(t_contains("abcabd", "abd", 3));        /* match after a near miss */
    CHECK(t_contains("dma,uart", "dma,x", 3));    /* only len characters used */
}

static void test_selected(void) {
    CHECK(t_selected("test_dma_copy", ""));
    CHECK(t_selected("test_dma_copy", 0));
    CHECK(t_selected("test_dma_copy", "dma"));
    CHECK(t_selected("test_dma_copy", "uart,dma"));
    CHECK(t_selected("test_dma_copy", "dma,uart"));
    CHECK(!t_selected("test_dma_copy", "uart,ram"));
    CHECK(!t_selected("test_dma_copy", ","));     /* empty fragments match nothing */
    CHECK(t_selected("test_dma_copy", ",copy"));
}

static void test_check_eq_evaluates_once(void) {
    uint32_t n = 0;
    CHECK_EQ(++n, 1);                             /* ++n must run exactly once */
    CHECK_EQ(n, 1);
}

#ifdef SELFTEST_FAILING
static void test_deliberate_failure(void) {
    CHECK_EQ(1, 2);
    CHECK(1 == 2);
}

static void test_no_checks(void) {
}
#endif

static const struct test_case tests[] = {
    TEST_CASE(test_checks_pass),
    TEST_CASE(test_contains),
    TEST_CASE(test_selected),
    TEST_CASE(test_check_eq_evaluates_once),
#ifdef SELFTEST_FAILING
    TEST_CASE(test_deliberate_failure),
    TEST_CASE(test_no_checks),
#endif
};

int main(void) {
    uart_puts("\n=== test framework self-test (host) ===\n");
    int rc = test_run(tests, TEST_COUNT(tests), TEST_FILTER);
    sim_exit(rc);
    return rc;
}
