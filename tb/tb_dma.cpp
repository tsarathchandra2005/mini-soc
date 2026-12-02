#include <cstdio>
#include <cstdint>
#include "Vdma_engine.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

#define MEM_BYTES 4096
#define R_SRC    0x00
#define R_DST    0x04
#define R_LEN    0x08
#define R_CTRL   0x0C
#define R_STATUS 0x10
#define ST_BUSY  1u
#define ST_DONE  2u
#define ST_ERR   4u

static Vdma_engine   *dut;
static VerilatedVcdC *tfp;
static uint64_t sim_time = 0, cycles = 0;
static int checks = 0, failures = 0;

static uint8_t  gold[MEM_BYTES];        // reference model of memory
static uint32_t mem[MEM_BYTES / 4];     // memory the engine really sees
static int      cur_ready = 0;
static uint32_t cur_rdata = 0;
static int      in_access = 0, wait_left = 0;
static int      max_wait = 3;           // 0 = no wait states
static uint32_t rng_state = 1;
static int      bus_bad = 0;
static uint64_t bus_accesses = 0;

#define CHECK(cond, ...) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("    FAIL (line %d): %s  ", __LINE__, #cond); \
        printf(__VA_ARGS__); printf("\n"); \
    } } while (0)

#define RUN(fn) do { \
    int _f = failures; \
    printf("[ RUN  ] " #fn "\n"); \
    fn(); \
    printf(failures == _f ? "[  OK  ] " #fn "\n" : "[ FAIL ] " #fn "\n"); \
    } while (0)

static uint32_t rnd() {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 16;
}

// One clock cycle. First the memory model decides its response for the NEXT
// edge (same registered-ready behaviour as soc_top), then the clock toggles.
static void tick() {
    int next_ready = 0;
    uint32_t next_rdata = cur_rdata;
    if (dut->m_valid && !cur_ready) {
        if (!in_access) {
            in_access = 1;
            wait_left = max_wait ? (int)(rnd() % (max_wait + 1)) : 0;
        }
        if (wait_left == 0) {
            next_ready = 1;
            in_access = 0;
            bus_accesses++;
            uint32_t addr = dut->m_addr;
            if (addr >= MEM_BYTES || (addr & 3)) {
                bus_bad++;
                next_rdata = 0;
            } else {
                uint32_t idx = addr >> 2;
                next_rdata = mem[idx];
                for (int b = 0; b < 4; b++) {
                    if (dut->m_wstrb & (1u << b)) {
                        uint32_t byte = (dut->m_wdata >> (8 * b)) & 0xffu;
                        mem[idx] = (mem[idx] & ~(0xffu << (8 * b))) | (byte << (8 * b));
                    }
                }
            }
        } else {
            wait_left--;
        }
    }
    dut->clk = 0; dut->eval(); tfp->dump(sim_time++);
    dut->clk = 1; dut->eval(); tfp->dump(sim_time++);
    cycles++;
    cur_ready = next_ready;
    cur_rdata = next_rdata;
    dut->m_ready = cur_ready;
    dut->m_rdata = cur_rdata;
}

static void do_reset() {
    dut->clk = 0; dut->resetn = 0;
    dut->reg_wr_en = 0; dut->reg_addr = 0; dut->reg_wdata = 0;
    dut->m_ready = 0; dut->m_rdata = 0;
    cur_ready = 0; cur_rdata = 0; in_access = 0; wait_left = 0;
    for (int i = 0; i < 4; i++) tick();
    dut->resetn = 1;
    tick();
}

static void reg_write(uint32_t addr, uint32_t val) {
    dut->reg_addr = addr; dut->reg_wdata = val; dut->reg_wr_en = 1;
    tick();
    dut->reg_wr_en = 0;
}

static uint32_t reg_read(uint32_t addr) {
    dut->reg_addr = addr;
    dut->eval();                         // read port is combinational
    return dut->reg_rdata;
}

static void set_mem_byte(uint32_t a, uint8_t v) {
    uint32_t sh = 8 * (a & 3);
    mem[a >> 2] = (mem[a >> 2] & ~(0xffu << sh)) | ((uint32_t)v << sh);
}
static uint8_t get_mem_byte(uint32_t a) {
    return (uint8_t)((mem[a >> 2] >> (8 * (a & 3))) & 0xffu);
}

static void init_memory(uint32_t seed) {
    rng_state = seed;
    for (uint32_t a = 0; a < MEM_BYTES; a++) {
        uint8_t v = (uint8_t)(rnd() & 0xffu);
        gold[a] = v;
        set_mem_byte(a, v);
    }
}

// Scoreboard: the whole memory must equal the reference model.
static void compare_memory(const char *what) {
    int bad = 0;
    for (uint32_t a = 0; a < MEM_BYTES; a++) {
        if (get_mem_byte(a) != gold[a]) {
            if (bad < 4)
                printf("    mismatch at 0x%03x: got 0x%02x expected 0x%02x\n",
                       (unsigned)a, (unsigned)get_mem_byte(a), (unsigned)gold[a]);
            bad++;
        }
    }
    CHECK(bad == 0, "%s: %d bytes differ from the reference model", what, bad);
}

static int wait_idle(int limit) {
    int n = 0;
    while ((reg_read(R_STATUS) & ST_BUSY) && n++ < limit) tick();
    return !(reg_read(R_STATUS) & ST_BUSY);
}

static void run_copy(uint32_t src, uint32_t dst, uint32_t len, const char *name) {
    reg_write(R_SRC, src);
    reg_write(R_DST, dst);
    reg_write(R_LEN, len);
    reg_write(R_STATUS, ST_DONE | ST_ERR);          // clear old flags
    reg_write(R_CTRL, 1);                           // start
    CHECK(wait_idle(200000), "%s: engine never became idle", name);
    uint32_t st = reg_read(R_STATUS);
    CHECK((st & ST_DONE) != 0, "%s: DONE should be set", name);
    CHECK((st & ST_BUSY) == 0, "%s: BUSY should be clear", name);
    CHECK((st & ST_ERR)  == 0, "%s: ERROR should be clear", name);
    for (uint32_t i = 0; i < len; i++) gold[dst + i] = gold[src + i];   // forward byte copy
    compare_memory(name);
    printf("      %-20s src=0x%03x dst=0x%03x len=%u\n",
           name, (unsigned)src, (unsigned)dst, (unsigned)len);
}

// ------------------------------------------------------------------ tests
static void test_reset_state() {
    CHECK(reg_read(R_STATUS) == 0, "status should be 0 after reset");
    CHECK(reg_read(R_SRC) == 0 && reg_read(R_DST) == 0 && reg_read(R_LEN) == 0,
          "SRC, DST, LEN should be 0 after reset");
    CHECK(reg_read(R_CTRL) == 0, "CTRL should be 0 after reset");
    CHECK(dut->m_valid == 0, "no bus request while idle");
}

static void test_register_readback() {
    reg_write(R_SRC, 0x12345678u);
    reg_write(R_DST, 0x9abcdef0u);
    reg_write(R_LEN, 0x00000abcu);
    CHECK(reg_read(R_SRC) == 0x12345678u, "SRC readback");
    CHECK(reg_read(R_DST) == 0x9abcdef0u, "DST readback");
    CHECK(reg_read(R_LEN) == 0x00000abcu, "LEN readback");
}

static void test_aligned_copy()   { run_copy(0x100, 0x200, 16, "aligned 16"); }

static void test_length_zero() {
    uint64_t before = bus_accesses;
    run_copy(0x100, 0x300, 0, "length zero");
    CHECK(bus_accesses == before, "a zero-length copy must not touch the bus");
}

static void test_length_one()     { run_copy(0x101, 0x303, 1, "length one"); }

static void test_unaligned() {
    run_copy(0x101, 0x203, 13, "unaligned 13");
    run_copy(0x1FF, 0x2F2, 33, "unaligned 33");
    run_copy(0x3FD, 0x402, 7,  "cross word edges");
}

static void test_overlap_forward() {
    run_copy(0x100, 0x104, 32, "overlap dst>src");   // ascending copy smears the pattern
}

static void test_large_copy()     { run_copy(0x000, 0x800, 1024, "large 1024"); }

static void test_back_to_back() {
    run_copy(0x100, 0x400, 8, "b2b first");
    run_copy(0x400, 0x500, 8, "b2b second");
    run_copy(0x500, 0x600, 8, "b2b third");
}

static void test_w1c_status() {
    run_copy(0x100, 0x600, 8, "w1c prep");
    CHECK((reg_read(R_STATUS) & ST_DONE) != 0, "DONE set after copy");
    reg_write(R_STATUS, ST_ERR);                // a zero in the DONE position must not clear it
    CHECK((reg_read(R_STATUS) & ST_DONE) != 0, "DONE must survive writing 0 to its bit");
    reg_write(R_STATUS, ST_DONE);
    CHECK((reg_read(R_STATUS) & ST_DONE) == 0, "writing 1 must clear DONE");
}

static void test_start_while_busy() {
    reg_write(R_SRC, 0x100);
    reg_write(R_DST, 0x400);
    reg_write(R_LEN, 64);
    reg_write(R_STATUS, ST_DONE | ST_ERR);
    reg_write(R_CTRL, 1);
    CHECK((reg_read(R_STATUS) & ST_BUSY) != 0, "busy right after start");
    reg_write(R_DST, 0x500);                    // must not disturb the running copy
    reg_write(R_CTRL, 1);                       // second start: rejected and flagged
    CHECK(wait_idle(200000), "engine never became idle");
    uint32_t st = reg_read(R_STATUS);
    CHECK((st & ST_DONE) != 0, "the first copy must still complete");
    CHECK((st & ST_ERR)  != 0, "the rejected start must set ERROR");
    CHECK(reg_read(R_DST) == 0x500, "DST register keeps the newly written value");
    for (uint32_t i = 0; i < 64; i++) gold[0x400 + i] = gold[0x100 + i];
    compare_memory("start while busy");
    reg_write(R_STATUS, ST_DONE | ST_ERR);
}

static void run_suite(int waits, uint32_t seed) {
    max_wait = waits;
    do_reset();
    init_memory(seed);
    RUN(test_reset_state);
    RUN(test_register_readback);
    RUN(test_aligned_copy);
    RUN(test_length_zero);
    RUN(test_length_one);
    RUN(test_unaligned);
    RUN(test_overlap_forward);
    RUN(test_large_copy);
    RUN(test_back_to_back);
    RUN(test_w1c_status);
    RUN(test_start_while_busy);
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);
    dut = new Vdma_engine;
    tfp = new VerilatedVcdC;
    dut->trace(tfp, 99);
    tfp->open("build/dma.vcd");

    printf("\n=== dma_engine testbench ===\n");
    printf("--- pass 1: no wait states ---\n");
    run_suite(0, 1);
    printf("--- pass 2: random wait states (0 to 3 cycles per access) ---\n");
    run_suite(3, 2);

    CHECK(bus_bad == 0, "the engine made %d illegal bus accesses", bus_bad);
    printf("\nChecks: %d, failed: %d  (%llu bus accesses, %llu cycles)\n",
           checks, failures, (unsigned long long)bus_accesses,
           (unsigned long long)cycles);

    tfp->close();
    dut->final();
    delete tfp;
    delete dut;
    return failures ? 1 : 0;
}
