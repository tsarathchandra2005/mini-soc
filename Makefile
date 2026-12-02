.RECIPEPREFIX = >
.PHONY: all run clean sim wave soc-fw soc-sim soc-wave dma-sim dma-wave \
        dma-regs-sim test-qemu test-soc regs regs-check tools-test host-test test-all mutate FORCE

# ---------- test selection (Day 8) and random seed (Day 9) ----------
# Examples:  make run TEST=timer      make soc-sim TEST=dma_copy,uart
#            make soc-sim SEED=1234 TEST=dma_random
# The stamp file changes only when TEST or SEED changes, so firmware is
# rebuilt exactly when the selection or the seed changes.
TEST ?=
SEED ?= 1
FILTER_STAMP = build/test_filter.stamp
FILTER_DEF   = -DTEST_FILTER='"$(TEST)"' -DTEST_SEED=$(SEED)u

$(FILTER_STAMP): FORCE
> mkdir -p build
> echo '$(TEST) $(SEED)' | cmp -s - $@ || echo '$(TEST) $(SEED)' > $@

FORCE:

# ---------- firmware layout (Day 10) ----------
# fw/common/   shared by every platform: test framework, printing, random
#              numbers and the tests that run everywhere (common_tests.h)
# fw/qemu/     QEMU platform: hal.h, startup, traps, linker script, its own tests
# fw/soc/      the SoC: hal.h, startup, linker script, DMA driver, its own tests
# fw/host/     the host (Linux) platform used to test the framework itself
# Each platform compiles with -Ifw/<platform> -Ifw/common, so #include <hal.h>
# finds that platform's hardware abstraction layer.
COMMON_HDRS = $(wildcard fw/common/*.h)

# ---------- firmware for QEMU (Days 1 and 2) ----------
CROSS  = riscv64-unknown-elf-
CC     = $(CROSS)gcc
ARCH   = -march=rv32imac_zicsr -mabi=ilp32
CFLAGS = -Ifw/qemu -Ifw/common $(ARCH) -O1 -g -Wall -ffreestanding -nostdlib -nostartfiles -Wl,--no-warn-rwx-segments

SRCS = fw/qemu/startup.S fw/qemu/trap.S fw/qemu/main.c
HDRS = $(wildcard fw/qemu/*.h) $(COMMON_HDRS)

all: build/app.elf

build/app.elf: $(SRCS) $(HDRS) fw/qemu/linker.ld $(FILTER_STAMP)
> mkdir -p build
> $(CC) $(CFLAGS) $(FILTER_DEF) -T fw/qemu/linker.ld $(SRCS) -o $@

run: build/app.elf
> qemu-system-riscv32 -machine virt -nographic -bios none -kernel build/app.elf

# Day 10: one name per platform for "run this platform's firmware tests".
test-qemu: run

test-soc: soc-sim

# ---------- serial transmitter testbench (Day 3) ----------
SIM_DIR = build/obj_uart_tx
SIM_EXE = $(SIM_DIR)/tb_uart_tx

$(SIM_EXE): rtl/uart_tx.v tb/tb_uart_tx.cpp
> mkdir -p build
> verilator --cc --exe --build --trace -Wno-fatal -Wno-WIDTH \
>   --Mdir $(SIM_DIR) --top-module uart_tx -GCLKS_PER_BIT=16 \
>   $(abspath rtl/uart_tx.v) $(abspath tb/tb_uart_tx.cpp) -o tb_uart_tx

sim: $(SIM_EXE)
> $(SIM_EXE)

wave: sim
> gtkwave build/uart_tx.vcd docs/waves/uart_tx.gtkw

# ---------- your own system-on-chip (Days 4 and 6) ----------
SOC_ARCH   = -march=rv32im -mabi=ilp32
SOC_CFLAGS = $(SOC_ARCH) -O1 -g -Wall -ffreestanding -nostdlib -nostartfiles -Wl,--no-warn-rwx-segments -Ifw/soc -Ifw/common
SOC_SRCS   = fw/soc/startup.S fw/soc/main.c
SOC_HDRS   = fw/soc/hal.h fw/soc/dma.h fw/soc/regs.h $(COMMON_HDRS)

build/soc_fw.elf: $(SOC_SRCS) $(SOC_HDRS) fw/soc/linker.ld $(FILTER_STAMP)
> mkdir -p build
> $(CC) $(SOC_CFLAGS) $(FILTER_DEF) -T fw/soc/linker.ld $(SOC_SRCS) -o $@

build/soc_fw.bin: build/soc_fw.elf
> $(CROSS)objcopy -O binary $< $@

build/soc_fw.hex: build/soc_fw.bin tools/makehex.py
> python3 tools/makehex.py $< 16384 > $@

soc-fw: build/soc_fw.hex

SOC_DIR = build/obj_soc
SOC_EXE = $(SOC_DIR)/tb_soc
SOC_RTL = rtl/soc_top.v rtl/uart_mmio.v rtl/uart_tx.v rtl/dma_engine.v rtl/picorv32.v

$(SOC_EXE): $(SOC_RTL) tb/tb_soc.cpp
> mkdir -p build
> verilator --cc --exe --build --trace -Wno-fatal -Wno-lint -Wno-style \
>   --Mdir $(SOC_DIR) --top-module soc_top \
>   $(abspath $(SOC_RTL)) $(abspath tb/tb_soc.cpp) -o tb_soc

soc-sim: $(SOC_EXE) build/soc_fw.hex
> $(SOC_EXE)

soc-wave: $(SOC_EXE) build/soc_fw.hex
> $(SOC_EXE) --trace || true
> gtkwave build/soc.vcd

# ---------- direct memory access engine testbench (Day 5) ----------
DMA_DIR = build/obj_dma
DMA_EXE = $(DMA_DIR)/tb_dma

$(DMA_EXE): rtl/dma_engine.v tb/tb_dma.cpp
> mkdir -p build
> verilator --cc --exe --build --trace -Wno-fatal -Wno-lint -Wno-style \
>   --Mdir $(DMA_DIR) --top-module dma_engine \
>   $(abspath rtl/dma_engine.v) $(abspath tb/tb_dma.cpp) -o tb_dma

dma-sim: $(DMA_EXE)
> $(DMA_EXE)

dma-wave: dma-sim
> gtkwave build/dma.vcd

# ---------- DMA registers: Verilog vs Python model (Day 9b) ----------
# tools/dma_regseq.py writes a random register sequence with the values the
# Python model predicts; tb_dma_regs replays it on the Verilog engine.
DMAREGS_DIR = build/obj_dma_regs
DMAREGS_EXE = $(DMAREGS_DIR)/tb_dma_regs
DMAREGS_SEQ = build/dma_regseq.txt

$(DMAREGS_EXE): rtl/dma_engine.v tb/tb_dma_regs.cpp
> mkdir -p build
> verilator --cc --exe --build -Wno-fatal -Wno-lint -Wno-style \
>   --Mdir $(DMAREGS_DIR) --top-module dma_engine \
>   $(abspath rtl/dma_engine.v) $(abspath tb/tb_dma_regs.cpp) -o tb_dma_regs

$(DMAREGS_SEQ): tools/dma_regseq.py tools/regmodel.py tools/regs.toml $(FILTER_STAMP)
> python3 tools/dma_regseq.py --seed $(SEED) -o $@

dma-regs-sim: $(DMAREGS_EXE) $(DMAREGS_SEQ)
> $(DMAREGS_EXE) $(DMAREGS_SEQ)

# ---------- register specification tools (Day 7) ----------
REGS_DEPS = tools/regs.toml tools/regmodel.py tools/gen_regs.py

regs:
> python3 tools/gen_regs.py

fw/soc/regs.h: $(REGS_DEPS)
> python3 tools/gen_regs.py

regs-check:
> python3 tools/gen_regs.py --check

tools-test:
> python3 -m unittest discover -s tools -p 'test_*.py' -v

# ---------- host self-test and run-everything (Day 8) ----------
HOST_CC     = gcc
HOST_CFLAGS = -std=c11 -O1 -g -Wall -Wextra -Werror -Ifw/host -Ifw/common

build/host_selftest: fw/host/selftest.c fw/host/hal.h $(COMMON_HDRS) $(FILTER_STAMP)
> mkdir -p build
> $(HOST_CC) $(HOST_CFLAGS) $(FILTER_DEF) fw/host/selftest.c -o $@

host-test: build/host_selftest
> ./build/host_selftest

test-all:
> python3 tools/run_all.py

# ---------- bug injection (Day 11) ----------
# Applies every mutant in tools/mutants.toml to a temporary copy of the project,
# runs the hardware tests, and reports the mutation score. Slow (minutes), so it
# is not part of test-all. Report: build/mutation/report.md
mutate:
> python3 tools/mutate.py

# ---------- housekeeping ----------
clean:
> rm -rf build
