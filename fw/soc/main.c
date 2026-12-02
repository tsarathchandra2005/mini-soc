/* SoC platform: shared tests from fw/common plus the tests for this SoC's
 * own hardware (serial port status and the DMA engine). */
#include <hal.h>
#include <test.h>
#include <common_tests.h>
#include <dma.h>
#include <rand.h>

#define BUF 256
static uint8_t src_buf[BUF] __attribute__((aligned(4)));
static uint8_t dst_buf[BUF] __attribute__((aligned(4)));
static uint8_t ref_buf[BUF] __attribute__((aligned(4)));

static void fill_pattern(uint8_t *p, uint32_t n, uint8_t seed) {
    for (uint32_t i = 0; i < n; i++) p[i] = (uint8_t)(seed + i * 7u);
}
static void fill_const(uint8_t *p, uint32_t n, uint8_t v) {
    for (uint32_t i = 0; i < n; i++) p[i] = v;
}
static void check_buffers_equal(const uint8_t *a, const uint8_t *b, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) CHECK_EQ(a[i], b[i]);
}

/* ---------------- tests from Day 4 (the shared ones moved to fw/common) ---------------- */
static void test_uart_status(void) {
    uint32_t guard = 0;
    while (!(REG32(UART_STATUS) & 1u) && guard++ < 100000) {}
    CHECK(REG32(UART_STATUS) & 1u);
}

/* ---------------- Day 6: DMA tests ---------------- */
static void test_dma_registers(void) {
    REG32(DMA_SRC) = 0x12345678u;
    REG32(DMA_DST) = 0x9ABCDEF0u;
    REG32(DMA_LEN) = 0x00000ABCu;
    CHECK_EQ(REG32(DMA_SRC), 0x12345678u);
    CHECK_EQ(REG32(DMA_DST), 0x9ABCDEF0u);
    CHECK_EQ(REG32(DMA_LEN), 0x00000ABCu);
    REG32(DMA_CTRL) = DMA_CTRL_IRQ_EN;
    CHECK_EQ(REG32(DMA_CTRL), DMA_CTRL_IRQ_EN);
    REG32(DMA_CTRL) = 0;
    CHECK_EQ(REG32(DMA_STATUS) & DMA_ST_BUSY, 0);
}

static void test_dma_copy_aligned(void) {
    fill_pattern(src_buf, BUF, 0x11);
    fill_const(dst_buf, BUF, 0xEE);
    uint32_t st = dma_copy(src_buf, dst_buf, 64);
    CHECK(st & DMA_ST_DONE);
    CHECK_EQ(st & DMA_ST_ERROR, 0);
    CHECK_EQ(st & DMA_ST_BUSY, 0);
    check_buffers_equal(dst_buf, src_buf, 64);
    for (uint32_t i = 64; i < BUF; i++) CHECK_EQ(dst_buf[i], 0xEE);   /* untouched */
}

static void test_dma_unaligned(void) {
    fill_pattern(src_buf, BUF, 0x20);
    fill_const(dst_buf, BUF, 0xEE);
    dma_copy(src_buf + 1, dst_buf + 3, 13);
    for (uint32_t i = 0; i < 13; i++) CHECK_EQ(dst_buf[3 + i], src_buf[1 + i]);
    CHECK_EQ(dst_buf[2], 0xEE);
    CHECK_EQ(dst_buf[16], 0xEE);

    fill_const(dst_buf, BUF, 0xEE);
    dma_copy(src_buf + 61, dst_buf + 130, 7);
    for (uint32_t i = 0; i < 7; i++) CHECK_EQ(dst_buf[130 + i], src_buf[61 + i]);
    CHECK_EQ(dst_buf[129], 0xEE);
    CHECK_EQ(dst_buf[137], 0xEE);
}

static void test_dma_length_zero(void) {
    fill_pattern(src_buf, BUF, 0x40);
    fill_const(dst_buf, BUF, 0xEE);
    uint32_t st = dma_copy(src_buf, dst_buf, 0);
    CHECK(st & DMA_ST_DONE);
    CHECK_EQ(st & DMA_ST_ERROR, 0);
    for (uint32_t i = 0; i < BUF; i++) CHECK_EQ(dst_buf[i], 0xEE);
}

static void test_dma_overlap_forward(void) {
    fill_pattern(src_buf, 64, 0x30);
    for (uint32_t i = 0; i < 64; i++) ref_buf[i] = src_buf[i];
    for (uint32_t i = 0; i < 32; i++) ref_buf[4 + i] = ref_buf[i];  /* forward byte copy */
    dma_copy(src_buf, src_buf + 4, 32);
    check_buffers_equal(src_buf, ref_buf, 64);
}

static void test_dma_large_copy(void) {
    fill_pattern(src_buf, BUF, 0x55);
    fill_const(dst_buf, BUF, 0);
    uint32_t st = dma_copy(src_buf, dst_buf, BUF);
    CHECK(st & DMA_ST_DONE);
    check_buffers_equal(dst_buf, src_buf, BUF);
}

static void test_dma_back_to_back(void) {
    fill_pattern(src_buf, BUF, 0x77);
    fill_const(dst_buf, BUF, 0);
    fill_const(ref_buf, BUF, 0);
    dma_copy(src_buf, dst_buf, 16);
    dma_copy(dst_buf, ref_buf, 16);
    check_buffers_equal(ref_buf, src_buf, 16);
}

static void test_dma_start_while_busy(void) {
    fill_pattern(src_buf, BUF, 0x66);
    fill_const(dst_buf, BUF, 0xEE);
    REG32(DMA_SRC) = (uint32_t)(uintptr_t)src_buf;
    REG32(DMA_DST) = (uint32_t)(uintptr_t)dst_buf;
    REG32(DMA_LEN) = BUF;
    dma_clear_flags();
    MEM_BARRIER();
    REG32(DMA_CTRL) = DMA_CTRL_START;
    uint32_t busy_seen = REG32(DMA_STATUS) & DMA_ST_BUSY;
    REG32(DMA_CTRL) = DMA_CTRL_START;               /* second start: must be rejected */
    dma_wait_idle(200000);
    MEM_BARRIER();
    uint32_t st = REG32(DMA_STATUS);
    CHECK(busy_seen != 0);
    CHECK(st & DMA_ST_DONE);                         /* first copy still completes */
    CHECK(st & DMA_ST_ERROR);                        /* rejected start is flagged */
    check_buffers_equal(dst_buf, src_buf, BUF);
    dma_clear_flags();
}

static void test_dma_bus_errors(void) {
    fill_pattern(src_buf, BUF, 0x5A);
    fill_const(dst_buf, BUF, 0xEE);
    uint32_t st;

    /* destination outside RAM */
    st = dma_run((uint32_t)(uintptr_t)src_buf, 0x20000000u, 8);
    CHECK(st & DMA_ST_ERROR);
    CHECK_EQ(st & DMA_ST_DONE, 0);
    CHECK_EQ(st & DMA_ST_BUSY, 0);
    dma_clear_flags();

    /* source outside RAM (first address after the 64 KiB) */
    st = dma_run(0x00010000u, (uint32_t)(uintptr_t)dst_buf, 8);
    CHECK(st & DMA_ST_ERROR);
    CHECK_EQ(st & DMA_ST_DONE, 0);
    CHECK_EQ(st & DMA_ST_BUSY, 0);
    CHECK_EQ(dst_buf[0], 0xEE);
    dma_clear_flags();

    /* the engine may not write to peripherals: serial data register */
    st = dma_run((uint32_t)(uintptr_t)src_buf, UART_DATA, 4);
    CHECK(st & DMA_ST_ERROR);
    CHECK_EQ(st & DMA_ST_DONE, 0);
    dma_clear_flags();

    /* and it must still work afterwards */
    st = dma_copy(src_buf, dst_buf, 4);
    CHECK(st & DMA_ST_DONE);
    CHECK_EQ(st & DMA_ST_ERROR, 0);
    check_buffers_equal(dst_buf, src_buf, 4);
}

/* Day 11: the specification gives the DMA a 4 KiB window but only five
 * registers (0x00-0x10). Every other offset must read as zero and ignore
 * writes. Before the fix, the engine decoded only 5 address bits, so the
 * registers repeated every 32 bytes: offset 0x20 was SRC again. */
static void test_dma_window_no_alias(void) {
    REG32(DMA_SRC) = 0x00001234u;
    REG32(DMA_LEN) = 0x00000056u;
    REG32(DMA_BASE + 0x20u)  = 0xFFFFFFFFu;     /* would be SRC if aliased */
    REG32(DMA_BASE + 0xFE8u) = 0xFFFFFFFFu;     /* 0xFE8 % 0x20 = 0x08: LEN */
    CHECK_EQ(REG32(DMA_SRC), 0x00001234u);
    CHECK_EQ(REG32(DMA_LEN), 0x00000056u);
    CHECK_EQ(REG32(DMA_BASE + 0x20u), 0);
    CHECK_EQ(REG32(DMA_BASE + 0x28u), 0);       /* would read LEN if aliased */
    CHECK_EQ(REG32(DMA_BASE + 0xFFCu), 0);      /* last word of the window */
}

/* The serial port had the same problem with 4 address bits: offset 0x14 read
 * STATUS again. Reads only, so a wrong design cannot print a stray character. */
static void test_uart_window_no_alias(void) {
    /* Wait until the transmitter is idle, so STATUS reads 1: only then would an
     * aliased read (which returns STATUS) be told apart from a correct 0. */
    uint32_t guard = 0;
    while (!(REG32(UART_STATUS) & 1u) && guard++ < 100000) {}
    uint32_t status = REG32(UART_STATUS) & 1u;
    uint32_t at14   = REG32(UART_BASE + 0x14u);  /* would be STATUS if aliased */
    uint32_t atff4  = REG32(UART_BASE + 0xFF4u);
    /* Read everything first: printing a failure message makes the port busy. */
    CHECK_EQ(status, 1);
    CHECK_EQ(at14, 0);
    CHECK_EQ(atff4, 0);
}

static void test_dma_irq_status(void) {
    fill_pattern(src_buf, BUF, 0x3C);

    /* interrupt enabled: the IRQ status bit follows DONE */
    REG32(DMA_SRC) = (uint32_t)(uintptr_t)src_buf;
    REG32(DMA_DST) = (uint32_t)(uintptr_t)dst_buf;
    REG32(DMA_LEN) = 4;
    dma_clear_flags();
    MEM_BARRIER();
    REG32(DMA_CTRL) = DMA_CTRL_START | DMA_CTRL_IRQ_EN;
    dma_wait_idle(200000);
    MEM_BARRIER();
    uint32_t st = REG32(DMA_STATUS);
    CHECK(st & DMA_ST_DONE);
    CHECK(st & DMA_ST_IRQ);
    dma_clear_flags();
    st = REG32(DMA_STATUS);
    CHECK_EQ(st & DMA_ST_DONE, 0);
    CHECK_EQ(st & DMA_ST_IRQ, 0);

    /* interrupt disabled: DONE is set but the IRQ bit stays 0 */
    st = dma_copy(src_buf, dst_buf, 4);              /* CTRL write has IRQ_EN = 0 */
    CHECK(st & DMA_ST_DONE);
    CHECK_EQ(st & DMA_ST_IRQ, 0);
    dma_clear_flags();
}

/* ---------------- Day 9: constrained-random DMA test ----------------
 *
 * Each iteration picks a random copy (length, source and destination
 * alignment, and how source and destination overlap), performs it twice:
 * once with the DMA engine on `arena` and once in software on `model`
 * (the reference), and then compares the whole of both arrays.
 *
 * "Constrained" random: values are not purely random, they are drawn so that
 * every interesting case (every length range, every alignment pair, every
 * overlap kind) is likely to happen. Coverage counters record which cases
 * really happened; the test keeps going until every case was seen.
 */
#define ARENA      1024u                 /* two halves of 512 bytes */
#define HALF       (ARENA / 2u)
#define MIN_ITERS  32u
#define MAX_ITERS  300u

static uint8_t arena[ARENA] __attribute__((aligned(4)));
static uint8_t model[ARENA] __attribute__((aligned(4)));

#define LEN_BINS 8u
static const uint32_t len_lo[LEN_BINS] = { 0, 1, 2, 4,  8, 16,  64, 128 };
static const uint32_t len_hi[LEN_BINS] = { 0, 1, 3, 7, 15, 63, 127, 256 };

enum { REL_DISJOINT, REL_FORWARD, REL_BACKWARD, REL_KINDS };
static const char *const rel_name[REL_KINDS] = {
    "disjoint", "overlap dst>src", "overlap dst<src"
};

/* Coverage counters: how often each case was exercised. */
static uint32_t cov_len[LEN_BINS];
static uint32_t cov_align[4][4];         /* [source % 4][destination % 4] */
static uint32_t cov_rel[REL_KINDS];

/* A start offset >= base with the given alignment (0..3), such that the
 * start is at most base + max_off. Needs max_off >= align. */
static uint32_t pick_start(uint32_t base, uint32_t max_off, uint32_t align) {
    return base + 4u * rand_range(0, (max_off - align) / 4u) + align;
}

static uint32_t len_bin(uint32_t len) {
    uint32_t b = 0;
    while (b + 1u < LEN_BINS && len >= len_lo[b + 1u]) b++;
    return b;
}

static uint32_t coverage_holes(void) {
    uint32_t holes = 0;
    for (uint32_t i = 0; i < LEN_BINS; i++) holes += cov_len[i] == 0;
    for (uint32_t s = 0; s < 4; s++)
        for (uint32_t d = 0; d < 4; d++) holes += cov_align[s][d] == 0;
    for (uint32_t r = 0; r < REL_KINDS; r++) holes += cov_rel[r] == 0;
    return holes;
}

/* Word-wise comparison of arena and model; returns the number of words that differ. */
static uint32_t arena_mismatches(void) {
    const uint32_t *a = (const uint32_t *)arena, *m = (const uint32_t *)model;
    uint32_t bad = 0;
    for (uint32_t i = 0; i < ARENA / 4u; i++) bad += a[i] != m[i];
    return bad;
}

static void print_coverage(uint32_t iters) {
    uart_puts("    coverage after "); uart_putdec(iters); uart_puts(" copies\n");
    uart_puts("      length bins:");
    for (uint32_t i = 0; i < LEN_BINS; i++) {
        uart_puts("  "); uart_putdec(len_lo[i]);
        if (len_hi[i] != len_lo[i]) { uart_putc('-'); uart_putdec(len_hi[i]); }
        uart_putc('='); uart_putdec(cov_len[i]);
    }
    uart_puts("\n      alignment (rows: source % 4, columns: destination % 4):\n");
    for (uint32_t s = 0; s < 4; s++) {
        uart_puts("        ");
        for (uint32_t d = 0; d < 4; d++) { uart_putdec(cov_align[s][d]); uart_putc(' '); }
        uart_putc('\n');
    }
    uart_puts("      overlap:");
    for (uint32_t r = 0; r < REL_KINDS; r++) {
        uart_puts("  "); uart_puts(rel_name[r]); uart_putc('='); uart_putdec(cov_rel[r]);
    }
    uart_puts("\n      holes: "); uart_putdec(coverage_holes()); uart_putc('\n');
}

static void test_dma_random(void) {
    rand_seed(TEST_SEED);
    uart_puts("    seed "); uart_putdec(TEST_SEED);
    uart_puts("  (replay with: make soc-sim SEED="); uart_putdec(TEST_SEED);
    uart_puts(" TEST=dma_random)\n");

    for (uint32_t i = 0; i < ARENA; i++) arena[i] = model[i] = (uint8_t)rand_u32();

    uint32_t iter = 0;
    while (iter < MAX_ITERS && (iter < MIN_ITERS || coverage_holes() != 0)) {
        /* ---- choose a random copy within the constraints ---- */
        uint32_t bin = rand_range(0, LEN_BINS - 1u);
        uint32_t len = rand_range(len_lo[bin], len_hi[bin]);
        uint32_t rel = len < 2u ? REL_DISJOINT : rand_range(0, REL_KINDS - 1u);
        uint32_t sa  = rand_range(0, 3);
        uint32_t src, dst;

        if (rel == REL_DISJOINT) {
            /* one block in each half, so they can never overlap */
            uint32_t da = rand_range(0, 3);
            uint32_t src_half = rand_range(0, 1);
            src = pick_start(src_half ? HALF : 0u, HALF - len, sa);
            dst = pick_start(src_half ? 0u : HALF, HALF - len, da);
        } else {
            /* distance 1..len-1, so the two blocks share bytes */
            uint32_t dist = rand_range(1, len - 1u);
            uint32_t low  = pick_start(0, ARENA - len - dist, sa);
            src = rel == REL_FORWARD ? low : low + dist;
            dst = rel == REL_FORWARD ? low + dist : low;
        }

        /* ---- reference model: ascending byte copy, like the hardware ---- */
        for (uint32_t i = 0; i < len; i++) model[dst + i] = model[src + i];

        /* ---- the real hardware ---- */
        uint32_t st  = dma_copy(arena + src, arena + dst, len);
        uint32_t bad = arena_mismatches();
        dma_clear_flags();

        cov_len[len_bin(len)]++;
        cov_align[src % 4u][dst % 4u]++;
        cov_rel[rel]++;
        iter++;

        uint32_t checks_failed = t_failed_checks;
        CHECK_EQ(st & (DMA_ST_BUSY | DMA_ST_DONE | DMA_ST_ERROR), DMA_ST_DONE);
        CHECK_EQ(bad, 0);
        if (t_failed_checks != checks_failed) {
            uart_puts("    failing copy #"); uart_putdec(iter);
            uart_puts(": src offset "); uart_putdec(src);
            uart_puts(", dst offset "); uart_putdec(dst);
            uart_puts(", len "); uart_putdec(len);
            uart_puts(", "); uart_puts(rel_name[rel]); uart_putc('\n');
            break;                       /* the arena is now wrong; stop here */
        }
    }

    print_coverage(iter);
    if (t_failed_checks == 0)            /* after a failed copy, holes are expected */
        CHECK_EQ(coverage_holes(), 0);   /* coverage closure */
}

static const struct test_case tests[] = {
    COMMON_TESTS
    TEST_CASE(test_uart_status),
    TEST_CASE(test_dma_registers),
    TEST_CASE(test_dma_copy_aligned),
    TEST_CASE(test_dma_unaligned),
    TEST_CASE(test_dma_length_zero),
    TEST_CASE(test_dma_overlap_forward),
    TEST_CASE(test_dma_large_copy),
    TEST_CASE(test_dma_back_to_back),
    TEST_CASE(test_dma_start_while_busy),
    TEST_CASE(test_dma_bus_errors),
    TEST_CASE(test_dma_window_no_alias),
    TEST_CASE(test_uart_window_no_alias),
    TEST_CASE(test_dma_irq_status),
    TEST_CASE(test_dma_random),
};

int main(void) {
    uart_puts("\n=== my own SoC: firmware tests ===\n");
    int rc = test_run(tests, TEST_COUNT(tests), TEST_FILTER);
    sim_exit(rc);
    return rc;
}
