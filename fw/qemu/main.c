/* QEMU platform: shared tests from fw/common plus the tests that need
 * machine-mode traps, the timer and (Day 13) supervisor mode with Sv32
 * virtual memory, which only QEMU has (PicoRV32 implements neither the
 * standard mtvec / mstatus / mret nor a memory-management unit). */
#include "hal.h"
#include "test.h"
#include "common_tests.h"
#include "sv32.h"

#define TICK_INTERVAL (TIMER_HZ / 1000)   /* 1 ms */

static volatile uint32_t g_ticks  = 0;
static volatile uint32_t g_ecalls = 0;

/* Day 13: a page fault that the running test expects. The handler records it
 * and skips the faulting load or store; any other fault is still fatal. */
static volatile uint32_t g_expect_fault = 0;
static volatile uint32_t g_fault_count, g_fault_cause, g_fault_tval;

#define CAUSE_ECALL_S          9
#define CAUSE_ECALL_M         11
#define CAUSE_LOAD_PAGE_FAULT 13
#define CAUSE_STORE_PAGE_FAULT 15

static void fatal_trap(uint32_t mcause, uint32_t mepc) {
    uart_puts("\nUNEXPECTED TRAP mcause="); uart_puthex(mcause);
    uart_puts(" mepc="); uart_puthex(mepc);
    uart_puts(" mtval="); uart_puthex(csr_read(mtval)); uart_puts("\n");
    sim_exit(2);
}

/* called from trap_entry in trap.S */
void trap_handler(uint32_t mcause, uint32_t mepc) {
    if (mcause & 0x80000000u) {                       /* interrupt */
        if ((mcause & 0x7fffffffu) == 7) {            /* machine timer */
            g_ticks++;
            mtimecmp_write(mtime_read() + TICK_INTERVAL);
        } else {
            fatal_trap(mcause, mepc);
        }
    } else {                                          /* exception */
        if (mcause == CAUSE_ECALL_M) {
            g_ecalls++;
            csr_write(mepc, mepc + 4);                /* skip the ecall */
        } else if (mcause == CAUSE_ECALL_S) {         /* leave_smode() */
            csr_set(mstatus, MSTATUS_MPP);            /* mret returns to machine mode */
            csr_write(mepc, mepc + 4);
        } else if (g_expect_fault &&
                   (mcause == CAUSE_LOAD_PAGE_FAULT || mcause == CAUSE_STORE_PAGE_FAULT)) {
            g_fault_count++;
            g_fault_cause = mcause;
            g_fault_tval  = csr_read(mtval);          /* the virtual address that faulted */
            /* Skip the instruction: 2 bytes if compressed (low bits != 11), else 4.
             * Code is identity-mapped, so mepc is also its physical address. */
            uint16_t first = *(volatile uint16_t *)(uintptr_t)mepc;
            csr_write(mepc, mepc + ((first & 3u) == 3u ? 4u : 2u));
        } else {
            fatal_trap(mcause, mepc);
        }
    }
}

static void test_ecall_trap(void) {
    uint32_t before = g_ecalls;
    __asm__ volatile("ecall");
    CHECK_EQ(g_ecalls, before + 1);
}

static void test_timer_interrupt(void) {
    g_ticks = 0;
    uint64_t start = mtime_read();
    mtimecmp_write(start + TICK_INTERVAL);
    csr_set(mie, 1u << 7);          /* enable timer interrupt source */
    csr_set(mstatus, 1u << 3);      /* enable interrupts globally */

    /* spin (not wfi) with a 200 ms timeout so a broken timer can't hang us */
    while (g_ticks < 5 && mtime_read() < start + TIMER_HZ / 5) {}

    csr_clear(mstatus, 1u << 3);
    csr_clear(mie, 1u << 7);
    mtimecmp_write(0xFFFFFFFFFFFFFFFFull);

    CHECK(g_ticks >= 5);
}

/* ---------------- Day 13: Sv32 virtual memory ----------------
 * Address space used by the tests (supervisor mode):
 *   0x80000000-0x803FFFFF  identity megapage, R W X: code, data, stack
 *   0xC0000000  VA_RW    -> page_a, R W
 *   0xC0001000  VA_RO    -> page_a, R only (same physical page, second name)
 *   0xC0002000  VA_NONE  -> not valid
 *   0xC0003000  VA_USER  -> page_a, R W U (a user page)
 * Code running in supervisor mode only loads and stores into variables; all
 * CHECKs run after leave_smode(), because printing needs the serial port,
 * which these page tables deliberately do not map. */
#define RAM_BASE  0x80000000u
#define VA_RW     0xC0000000u
#define VA_RO     0xC0001000u
#define VA_NONE   0xC0002000u
#define VA_USER   0xC0003000u

static page_table_t root_table, leaf_table;
static uint32_t page_a[1024] __attribute__((aligned(PAGE_SIZE)));
static uint32_t page_b[1024] __attribute__((aligned(PAGE_SIZE)));
extern char _stack_top[];

static void mmu_setup(void) {
    for (int i = 0; i < 1024; i++) { root_table[i] = 0; leaf_table[i] = 0; }
    map_megapage(root_table, RAM_BASE, RAM_BASE, PTE_R | PTE_W | PTE_X);
    map_table(root_table, VA_RW, leaf_table);          /* VPN[1] 0x300 -> second level */
    map_page(leaf_table, VA_RW,   page_a, PTE_R | PTE_W);
    map_page(leaf_table, VA_RO,   page_a, PTE_R);
    map_page(leaf_table, VA_USER, page_a, PTE_R | PTE_W | PTE_U);
    /* VA_NONE stays 0: V = 0, not mapped */
    pmp_allow_all();
    satp_enable(root_table);
    g_fault_count = 0; g_fault_cause = 0; g_fault_tval = 0;
}

static void mmu_teardown(void) {
    g_expect_fault = 0;
    satp_disable();
    csr_clear(mstatus, MSTATUS_SUM);
}

static void test_sv32_setup(void) {
    /* The identity megapage must cover everything the program touches. */
    CHECK((uintptr_t)_stack_top <= RAM_BASE + MEGAPAGE_SIZE);
    CHECK_EQ((uintptr_t)root_table & (PAGE_SIZE - 1), 0);
    mmu_setup();
    uint32_t satp_value = csr_read(satp);
    mmu_teardown();
    CHECK_EQ(satp_value, SATP_MODE_SV32 | ((uint32_t)(uintptr_t)root_table >> 12));
    CHECK_EQ(csr_read(satp), 0);
    CHECK_EQ(root_table[VPN1(RAM_BASE)] & (PTE_V | PTE_R | PTE_W | PTE_X), PTE_V | PTE_R | PTE_W | PTE_X);
    CHECK_EQ(root_table[VPN1(VA_RW)] & (PTE_R | PTE_W | PTE_X), 0);   /* a pointer, not a leaf */
}

static void test_sv32_translation(void) {
    page_a[0] = 0; page_a[1] = 0;
    mmu_setup();
    enter_smode();
    REG32(VA_RW)     = 0xCAFEF00Du;        /* a virtual address ...            */
    REG32(VA_RW + 4) = 0x12345678u;
    uint32_t other_name = REG32(VA_RO + 4); /* the same page under another name */
    leave_smode();
    mmu_teardown();
    CHECK_EQ(page_a[0], 0xCAFEF00Du);      /* ... reached this physical memory */
    CHECK_EQ(page_a[1], 0x12345678u);
    CHECK_EQ(other_name, 0x12345678u);
    CHECK_EQ(g_fault_count, 0);
}

static void test_sv32_read_only_page(void) {
    page_a[2] = 0x11111111u;
    mmu_setup();
    g_expect_fault = 1;
    enter_smode();
    REG32(VA_RO + 8) = 0x22222222u;         /* W = 0: store page fault, skipped */
    uint32_t seen = REG32(VA_RO + 8);       /* R = 1: reading is allowed */
    leave_smode();
    mmu_teardown();
    CHECK_EQ(g_fault_count, 1);
    CHECK_EQ(g_fault_cause, CAUSE_STORE_PAGE_FAULT);
    CHECK_EQ(g_fault_tval, VA_RO + 8);
    CHECK_EQ(page_a[2], 0x11111111u);       /* the store did not happen */
    CHECK_EQ(seen, 0x11111111u);
}

static void test_sv32_unmapped_page(void) {
    mmu_setup();
    g_expect_fault = 1;
    enter_smode();
    (void)REG32(VA_NONE + 0x10);            /* V = 0: load page fault */
    leave_smode();
    mmu_teardown();
    CHECK_EQ(g_fault_count, 1);
    CHECK_EQ(g_fault_cause, CAUSE_LOAD_PAGE_FAULT);
    CHECK_EQ(g_fault_tval, VA_NONE + 0x10);
}

static void test_sv32_user_page_needs_sum(void) {
    page_a[3] = 0x55AA55AAu;
    mmu_setup();
    g_expect_fault = 1;
    enter_smode();
    (void)REG32(VA_USER + 12);              /* U = 1 and SUM = 0: load page fault */
    leave_smode();
    uint32_t faults_without_sum = g_fault_count;
    uint32_t cause_without_sum  = g_fault_cause;
    csr_set(mstatus, MSTATUS_SUM);          /* permit supervisor access to user pages */
    enter_smode();
    uint32_t with_sum = REG32(VA_USER + 12);
    leave_smode();
    mmu_teardown();
    CHECK_EQ(faults_without_sum, 1);
    CHECK_EQ(cause_without_sum, CAUSE_LOAD_PAGE_FAULT);
    CHECK_EQ(g_fault_count, 1);             /* no second fault with SUM = 1 */
    CHECK_EQ(with_sum, 0x55AA55AAu);
}

static void test_sv32_remap_after_sfence(void) {
    page_a[4] = 0xAAAAAAAAu;
    page_b[4] = 0xBBBBBBBBu;
    mmu_setup();
    enter_smode();
    uint32_t before = REG32(VA_RW + 16);
    leave_smode();
    map_page(leaf_table, VA_RW, page_b, PTE_R | PTE_W);   /* change the table in memory */
    sfence_vma();                                          /* forget cached translations */
    enter_smode();
    uint32_t after = REG32(VA_RW + 16);
    leave_smode();
    mmu_teardown();
    CHECK_EQ(before, 0xAAAAAAAAu);
    CHECK_EQ(after, 0xBBBBBBBBu);
}

static const struct test_case tests[] = {
    COMMON_TESTS
    TEST_CASE(test_ecall_trap),
    TEST_CASE(test_timer_interrupt),
    TEST_CASE(test_sv32_setup),
    TEST_CASE(test_sv32_translation),
    TEST_CASE(test_sv32_read_only_page),
    TEST_CASE(test_sv32_unmapped_page),
    TEST_CASE(test_sv32_user_page_needs_sum),
    TEST_CASE(test_sv32_remap_after_sfence),
};

int main(void) {
    uart_puts("\n=== mini-soc firmware tests ===\n");
    int rc = test_run(tests, TEST_COUNT(tests), TEST_FILTER);
    sim_exit(rc);
    return rc;
}
