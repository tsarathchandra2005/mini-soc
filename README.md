# mini-soc

A small RISC-V system-on-chip and the test infrastructure around it, built to
practise the bring-up and verification workflow of a chip team: **one test
framework whose tests run on more than one platform**, register tooling
generated from a single specification, reference models, constrained-random
tests with coverage, deliberate bug injection to measure test quality, and
continuous integration.

Everything runs on a laptop with free tools: the RISC-V GCC cross-compiler,
QEMU, Verilator and Python.

```
$ make test-all
Platform  Description                             Result  Pass/Fail
--------  --------------------------------------  ------  ---------
regs      Register specification check            PASS    -
tools     Python unit tests                       PASS    81/0
host      Test framework self-test on the host    PASS    4/0
qemu      Firmware tests on QEMU                  PASS    13/0
uart      uart_tx testbench (Verilator)           PASS    -          65 checks
dma       dma_engine testbench (Verilator)        PASS    22/0
dmaregs   DMA registers: Verilog vs Python model  PASS    -          3008 checks
soc       Firmware tests on the SoC (Verilator)   PASS    19/0

Overall: PASS (8 of 8 platforms passed)
```

## Architecture

```mermaid
flowchart LR
    subgraph soc["SoC (Verilog, simulated with Verilator)"]
        cpu["PicoRV32<br/>RV32IM core"]
        dma["DMA engine<br/>byte copy, IRQ status"]
        arb{{"round-robin<br/>arbiter + decoder"}}
        ram[("RAM 64 KiB<br/>0x0000_0000")]
        uart["UART 8N1<br/>0x1000_0000"]
        dregs["DMA registers<br/>0x1000_1000"]
        sim["sim control<br/>0x0010_0000"]
        cpu -- master --> arb
        dma -- "master (RAM only)" --> arb
        arb --> ram
        arb --> uart
        arb --> dregs
        arb --> sim
        dregs -.- dma
    end

    subgraph fw["Firmware (C, bare metal)"]
        common["fw/common<br/>test.h, print.h, rand.h,<br/>common_tests.h"]
        hq["fw/qemu/hal.h"]
        hs["fw/soc/hal.h"]
        hh["fw/host/hal.h"]
        common --> hq & hs & hh
    end

    spec[["tools/regs.toml<br/>register specification"]]
    spec -- gen_regs.py --> regsh["fw/soc/regs.h"]
    spec -- gen_regs.py --> regsvh["rtl/soc_regs.vh"]
    spec -- gen_regs.py --> regsmd["docs/registers.md"]
    spec -- regmodel.py --> model["Python register model<br/>(dmaregs comparison)"]

    hq --> qemu["QEMU virt<br/>RV32IMAC + Sv32 MMU"]
    hs --> soc
    hh --> host["Linux host<br/>(framework self-test)"]
```

The same test source (`fw/common/common_tests.h`) is compiled for QEMU and for
the Verilog SoC. A platform only has to provide a two-function hardware
abstraction layer (`uart_putc`, `sim_exit`), a name, and the linker symbols
`_bss_start` / `_bss_end`.

### Memory map (SoC)

| Address | Device | Notes |
|---|---|---|
| `0x0000_0000`-`0x0000_FFFF` | RAM, 64 KiB | firmware loaded with `$readmemh` |
| `0x0010_0000` | simulation control | write `0x5555` = pass, `0x3333 \| code<<16` = fail |
| `0x1000_0000` | UART | DATA `+0x0`, STATUS `+0x4` (bit 0 = ready) |
| `0x1000_1000` | DMA engine | SRC, DST, LEN, CTRL, STATUS; see [docs/registers.md](docs/registers.md) |

Each device owns a 4 KiB window; offsets without a register read as zero and
ignore writes. The DMA engine may only access RAM; any other address returns a
bus error and sets its ERROR flag.

## Quick start

Ubuntu 24.04 (native or WSL):

```sh
sudo apt-get install make gcc g++ python3 gcc-riscv64-unknown-elf qemu-system-misc verilator
make test-all                 # every platform, one table, exit status 0 only if all pass
```

Other useful commands:

| Task | Command |
|---|---|
| Firmware tests on QEMU / on the SoC | `make test-qemu`, `make test-soc` |
| Only tests whose names contain a fragment | `make test-soc TEST=dma_random` |
| Replay a random run with another seed | `make test-soc SEED=1234 TEST=dma_random` |
| Register comparison against the Python model | `make dma-regs-sim SEED=7` |
| Regenerate / check register files | `make regs`, `make regs-check` |
| Python unit tests | `make tools-test` |
| Mutation analysis (bug injection) | `make mutate`, then `build/mutation/report.md` |
| Waveforms of the UART testbench | `make wave` (GTKWave) |

Results of `make test-all` are also written to `build/results.json`,
`build/junit.xml` and `build/logs/<platform>.log`.

## What is verified, and how

| Technique | Where |
|---|---|
| Directed firmware tests with a small C framework (test registry, build-time filter, a test with zero checks fails) | `fw/common/test.h`, `fw/*/main.c` |
| Self-test of the framework itself on the host | `fw/host/selftest.c`, `tools/test_framework.py` |
| Reference-model testbench with random wait states | `tb/tb_dma.cpp` |
| Constrained-random DMA copies against a software model, with functional coverage (8 length bins, 16 alignment pairs, 3 overlap kinds) run to closure | `test_dma_random` in `fw/soc/main.c`, `fw/common/rand.h` |
| Register behaviour compared with a Python model generated from the specification (seeded random sequence, every read predicted) | `tools/dma_regseq.py`, `tb/tb_dma_regs.cpp` |
| Single source of truth for registers: C header, Verilog macros and documentation generated, and checked against the RTL | `tools/regs.toml`, `tools/gen_regs.py` |
| Supervisor mode and Sv32 virtual memory: translation, read-only and unmapped pages, user pages and SUM, remapping with `sfence.vma` | `fw/qemu/sv32.h`, `test_sv32_*` in `fw/qemu/main.c` |
| Mutation analysis: 19 deliberate RTL bugs, each in a temporary copy | `tools/mutants.toml`, `tools/mutate.py` |
| Continuous integration on every push; mutation analysis weekly | `.github/workflows/ci.yml` |

### Test reuse across platforms

| Tests | QEMU | SoC | Why |
|---|:-:|:-:|---|
| framework sanity, RAM pattern, byte/halfword access, `.bss` covers small data, random generator | yes | yes | shared source, `fw/common/common_tests.h` |
| ecall trap, timer interrupt | yes | no | PicoRV32 does not implement the standard trap CSRs |
| Sv32 virtual memory (6 tests) | yes | no | PicoRV32 has no supervisor mode or MMU |
| UART status, register windows | no | yes | QEMU's UART has no status to poll |
| DMA (directed and constrained-random) | no | yes | the engine exists only in the Verilog SoC |

### Mutation analysis

`make mutate` injects each bug from `tools/mutants.toml` into a fresh copy of
the project and runs the hardware-related platforms. Latest result: **18 of 19
mutants killed (95 %)**.

| Area | Mutants | Killed by |
|---|---|---|
| DMA engine (11): write strobe, length, pointers, write-one-to-clear, IRQ enable, length 0, start while busy, read error | 11 killed | `dma`, `dmaregs`, `soc` |
| Bus (5): DMA reaching devices, arbiter priority (both ways), window decoding (both devices) | 4 killed, 1 survived | `soc` |
| UART transmitter (3): stop bit, bit order, ready | 3 killed | `uart`, `soc` |

The survivor makes the arbiter give the processor fixed priority. It is
equivalent in this system: the full SoC run takes exactly the same number of
cycles with and without it (1,514,415), because PicoRV32 leaves at least one
idle cycle between its own bus requests, so the DMA engine is never starved.
Killing it needs a stand-alone arbiter testbench with back-to-back requests.

### Bugs found by the tests

- **Small-data sections outside `.bss`** (QEMU linker script): the shared test
  `test_bss_covers_small_data` failed; `.sbss` variables were placed after
  `_bss_end` and never cleared. Hidden by QEMU's zeroed memory.
- **Register aliasing** in the SoC address decoder: the DMA registers repeated
  every 32 bytes through their 4 KiB window (offset `0x20` wrote SRC). Tests
  written first, failed, then the decoder was fixed and the rule recorded in
  the register specification.

### Waveform: the UART transmitter

![UART transmitter waveform in GTKWave](docs/waves/uart_tx_frame.png)

Verilator trace of `tb/tb_uart_tx.cpp`, viewed in GTKWave (`make wave`). After
reset the testbench sends 0x00, 0xFF and 0x55 back to back. For each byte,
`valid` pulses once, `ready` drops for the whole frame, and `state` steps
START (1), DATA (2), STOP (3). `tx` sends a 0 start bit, the eight data bits
least significant first, and a 1 stop bit; for 0x55 this is the alternating
1, 0, 1, 0 pattern. `shreg` shifts right once per bit (FF, 7F, 3F, ... and
55, 2A, 15, ...) while `bit_idx` counts 0 to 7. Each bit lasts
`CLKS_PER_BIT` = 16 clock cycles, so a frame is 160 cycles (the time axis
counts half clock cycles).

## Repository layout

```
fw/common/    test framework and tests shared by every platform
fw/qemu/      QEMU platform: startup, trap handler, Sv32 helpers, QEMU-only tests
fw/soc/       SoC platform: startup, DMA driver helpers, SoC-only tests, regs.h (generated)
fw/host/      host platform for the framework self-test
rtl/          Verilog: SoC top level, DMA engine, UART; PicoRV32 (third party)
tb/           Verilator C++ testbenches
tools/        register generator and model, test runner, mutation tool, unit tests
docs/         generated register documentation; demo script; waveform screenshots
.github/      continuous integration workflow
```

## Limitations

- **No silicon and no emulator.** The two platforms are QEMU (a functional
  model, no timing) and a cycle-based Verilator simulation of the Verilog SoC.
- **The platforms are different machines.** QEMU's `virt` board and the SoC
  share the test framework and five tests, not their hardware; trap, timer and
  MMU tests run on QEMU only, UART-status and DMA tests on the SoC only.
- **PicoRV32 is configured without interrupts, compressed instructions or a
  standard trap model**, so the SoC firmware polls.
- **No SystemVerilog/UVM testbench, no formal verification, no gate-level or
  timing analysis.** The DMA engine copies one byte per bus access and is not
  designed for performance.
- **Coverage is functional coverage defined by hand** (the bins listed above),
  not code coverage collected by a simulator.

## Licence and credits

`rtl/picorv32.v` is PicoRV32 by Claire Xenia Wolf, ISC licence (notice kept in
the file). The rest of the repository is the author's own work.
