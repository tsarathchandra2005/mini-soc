#include <cstdio>
#include <cstdint>
#include "Vuart_tx.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

#define CLKS_PER_BIT 16   // must match -GCLKS_PER_BIT in the Makefile

static Vuart_tx      *dut;
static VerilatedVcdC *tfp;
static uint64_t sim_time = 0;   // waveform time
static uint64_t cycles   = 0;   // clock cycles
static int checks = 0, failures = 0;

#define CHECK(cond, ...) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("    FAIL (line %d): %s  ", __LINE__, #cond); \
        printf(__VA_ARGS__); printf("\n"); \
    } } while (0)

// One full clock cycle: falling edge, then rising edge.
// Inputs set before calling tick() are seen at the rising edge.
static void tick() {
    dut->clk = 0; dut->eval(); tfp->dump(sim_time++);
    dut->clk = 1; dut->eval(); tfp->dump(sim_time++);
    cycles++;
}

static void do_reset() {
    dut->clk = 0; dut->rst_n = 0; dut->valid = 0; dut->data = 0;
    for (int i = 0; i < 4; i++) tick();
    dut->rst_n = 1;
    tick();
}

// Send one byte and decode it from the tx pin like a real receiver.
static void send_and_check(uint8_t byte) {
    int guard = 0;
    while (!dut->ready && guard++ < 10000) tick();
    CHECK(dut->ready == 1, "DUT never became ready");

    dut->data = byte;
    dut->valid = 1;
    tick();                       // rising edge here accepts the byte
    dut->valid = 0;
    uint64_t t0 = cycles;

    CHECK(dut->ready == 0, "ready should drop once a frame starts");

    for (int i = 0; i < CLKS_PER_BIT / 2; i++) tick();   // middle of start bit
    CHECK(dut->tx == 0, "start bit should be 0");

    uint8_t rx = 0;
    for (int b = 0; b < 8; b++) {                        // middle of each data bit
        for (int i = 0; i < CLKS_PER_BIT; i++) tick();
        rx |= (uint8_t)((dut->tx & 1) << b);
    }

    for (int i = 0; i < CLKS_PER_BIT; i++) tick();       // middle of stop bit
    CHECK(dut->tx == 1, "stop bit should be 1");

    guard = 0;
    while (!dut->ready && guard++ < 10000) tick();       // frame end
    uint64_t frame = cycles - t0;

    CHECK(rx == byte, "sent 0x%02x, received 0x%02x", byte, rx);
    CHECK(frame == 10u * CLKS_PER_BIT,
          "frame took %llu cycles, expected %u",
          (unsigned long long)frame, 10u * CLKS_PER_BIT);
    CHECK(dut->tx == 1, "line should idle high after the frame");

    printf("[%s] send 0x%02x -> got 0x%02x, frame = %llu cycles\n",
           (rx == byte && frame == 10u * CLKS_PER_BIT) ? "  OK  " : " FAIL ",
           byte, rx, (unsigned long long)frame);
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    dut = new Vuart_tx;
    tfp = new VerilatedVcdC;
    dut->trace(tfp, 99);
    tfp->open("build/uart_tx.vcd");

    printf("\n=== uart_tx testbench (CLKS_PER_BIT=%d) ===\n", CLKS_PER_BIT);

    do_reset();
    printf("[ RUN  ] reset state\n");
    CHECK(dut->tx == 1,    "tx should idle high after reset");
    CHECK(dut->ready == 1, "ready should be 1 after reset");

    const uint8_t patterns[] = {0x00, 0xFF, 0x55, 0xAA, 0xA5, 0x01, 0x80, 'H', 'i'};
    for (unsigned i = 0; i < sizeof(patterns); i++)
        send_and_check(patterns[i]);          // back-to-back frames

    printf("\nChecks: %d, failed: %d\n", checks, failures);

    tfp->close();
    dut->final();
    delete tfp;
    delete dut;
    return failures ? 1 : 0;
}
