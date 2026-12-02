#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
#include "Vsoc_top.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

#define CLKS_PER_BIT 16
#define MAX_CYCLES   20000000ull   // Day 9: the random DMA test needs more cycles

static Vsoc_top      *dut;
static VerilatedVcdC *tfp = nullptr;
static uint64_t sim_time = 0, cycles = 0;
static std::string uart_out;
static int framing_errors = 0;

// Serial receiver: decodes the tx pin and prints each character.
static void uart_monitor(int tx) {
    static int state = 0, cnt = 0, bitn = 0;
    static uint8_t byte = 0;
    switch (state) {
    case 0:                                   // idle: wait for the start bit
        if (tx == 0) { state = 1; cnt = 0; }
        break;
    case 1:                                   // middle of the start bit
        if (++cnt == CLKS_PER_BIT / 2) {
            if (tx == 0) { state = 2; cnt = 0; bitn = 0; byte = 0; }
            else state = 0;
        }
        break;
    case 2:                                   // middle of each data bit
        if (++cnt == CLKS_PER_BIT) {
            cnt = 0;
            byte |= (uint8_t)((tx & 1) << bitn);
            if (++bitn == 8) state = 3;
        }
        break;
    case 3:                                   // middle of the stop bit
        if (++cnt == CLKS_PER_BIT) {
            if (tx == 1) { putchar(byte); uart_out.push_back((char)byte); }
            else { framing_errors++; printf("\n[monitor] framing error\n"); }
            state = 0;
        }
        break;
    }
}

static void tick() {
    dut->clk = 0; dut->eval(); if (tfp) tfp->dump(sim_time++);
    dut->clk = 1; dut->eval(); if (tfp) tfp->dump(sim_time++);
    cycles++;
    uart_monitor(dut->uart_tx_pin);
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    bool trace = false;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--trace")) trace = true;

    Verilated::traceEverOn(trace);
    dut = new Vsoc_top;
    if (trace) {
        tfp = new VerilatedVcdC;
        dut->trace(tfp, 99);
        tfp->open("build/soc.vcd");
    }

    dut->clk = 0; dut->resetn = 0;
    for (int i = 0; i < 20; i++) tick();
    dut->resetn = 1;

    while (!dut->done && !dut->trap && cycles < MAX_CYCLES) tick();
    for (int i = 0; i < CLKS_PER_BIT * 12; i++) tick();   // let the last character finish
    fflush(stdout);

    printf("\n[SoC] stopped after %llu cycles, exit word 0x%08x\n",
           (unsigned long long)cycles, (unsigned)dut->exit_word);

    int fail = 0;
    if (dut->trap)  { printf("[SoC] FAIL: processor trapped (illegal or misaligned instruction)\n"); fail = 1; }
    if (!dut->done) { printf("[SoC] FAIL: firmware never signalled completion\n"); fail = 1; }
    else if (dut->exit_word != 0x5555u) { printf("[SoC] FAIL: firmware reported failure\n"); fail = 1; }
    if (dut->bus_error)  { printf("[SoC] FAIL: access to an unmapped address\n"); fail = 1; }
    if (framing_errors)  { printf("[SoC] FAIL: serial framing errors\n"); fail = 1; }
    if (uart_out.find("=== my own SoC") == std::string::npos) {
        printf("[SoC] FAIL: expected banner not seen\n"); fail = 1;
    }
    printf("[SoC] RESULT: %s\n", fail ? "FAIL" : "PASS");

    if (tfp) { tfp->close(); delete tfp; }
    dut->final();
    delete dut;
    return fail;
}
