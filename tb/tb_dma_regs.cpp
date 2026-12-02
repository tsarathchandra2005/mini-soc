// Day 9b: replay a register sequence on the Verilog DMA engine and compare
// every read with the value the Python model predicted.
//
//   build/obj_dma_regs/tb_dma_regs build/dma_regseq.txt
//
// The sequence comes from tools/dma_regseq.py. After every write the
// testbench clocks the engine until it is idle again. Any bus access the
// engine makes is answered with an error (this bench has no memory), which
// is exactly what the Python model assumes.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include "Vdma_engine.h"
#include "verilated.h"

#define ST_BUSY 1u

static Vdma_engine *dut;
static uint64_t cycles = 0;
static int checks = 0, failures = 0;

// One clock cycle. The bus answers one cycle after a request, always with
// m_error = 1, using the same registered-ready timing as soc_top.
static void tick() {
    int answer = dut->m_valid && !dut->m_ready;
    dut->clk = 0; dut->eval();
    dut->clk = 1; dut->eval();
    cycles++;
    dut->m_ready = answer;
    dut->m_error = answer;
    dut->m_rdata = 0;
}

static void reg_write(uint32_t off, uint32_t val) {
    dut->reg_addr = off; dut->reg_wdata = val; dut->reg_wr_en = 1;
    tick();
    dut->reg_wr_en = 0;
}

static uint32_t reg_read(uint32_t off) {
    dut->reg_addr = off;
    dut->eval();                               // the read port is combinational
    return dut->reg_rdata;
}

static bool wait_idle(int limit) {
    for (int i = 0; i < limit; i++) {
        if (!(reg_read(0x10) & ST_BUSY) && !dut->m_valid) return true;
        tick();
    }
    return false;
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    if (argc < 2) { fprintf(stderr, "usage: %s <sequence file>\n", argv[0]); return 2; }
    FILE *fh = fopen(argv[1], "r");
    if (!fh) { perror(argv[1]); return 2; }

    dut = new Vdma_engine;
    dut->clk = 0; dut->resetn = 0;
    dut->reg_wr_en = 0; dut->reg_addr = 0; dut->reg_wdata = 0;
    dut->m_ready = 0; dut->m_error = 0; dut->m_rdata = 0;
    for (int i = 0; i < 4; i++) tick();
    dut->resetn = 1;
    tick();

    printf("\n=== DMA registers: Verilog engine vs Python model ===\n");
    char line[128];
    int lineno = 0, writes = 0, reads = 0;
    while (fgets(line, sizeof line, fh)) {
        lineno++;
        if (line[0] == '#' || line[0] == '\n') { if (lineno == 1) printf("%s", line); continue; }
        char op;
        unsigned off, val;
        if (sscanf(line, " %c %x %x", &op, &off, &val) != 3 || (op != 'W' && op != 'R')) {
            printf("line %d: cannot parse: %s", lineno, line);
            failures++;
            continue;
        }
        if (op == 'W') {
            reg_write(off, val);
            writes++;
            checks++;
            if (!wait_idle(1000)) {
                failures++;
                printf("    FAIL line %d: engine still busy 1000 cycles after W %02x %08x\n",
                       lineno, off, val);
            }
        } else {
            uint32_t got = reg_read(off);
            reads++;
            checks++;
            if (got != val) {
                failures++;
                if (failures <= 10)
                    printf("    FAIL line %d: R %02x  got %08x  expected %08x\n",
                           lineno, off, (unsigned)got, val);
            }
        }
    }
    fclose(fh);

    printf("%d writes, %d reads replayed in %llu cycles\n",
           writes, reads, (unsigned long long)cycles);
    printf("Checks: %d, failed: %d\n", checks, failures);
    printf("RESULT: %s\n", failures || checks == 0 ? "FAIL" : "PASS");
    dut->final();
    delete dut;
    return failures || checks == 0 ? 1 : 0;
}
