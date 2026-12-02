// GENERATED FILE - DO NOT EDIT.
// Source of truth: tools/regs.toml   Generator: tools/gen_regs.py
`ifndef SOC_REGS_VH
`define SOC_REGS_VH

// Memory RAM
`define RAM_BASE 32'h00000000
`define RAM_SIZE 32'h00010000

// SYSCON: Simulation control: ends the simulation and reports a result.
`define SYSCON_BASE 32'h00100000
`define SYSCON_SIZE 32'h00001000
`define SYSCON_EXIT_OFFSET 32'h00000000
`define SYSCON_EXIT_RESULT_MSB 15
`define SYSCON_EXIT_RESULT_LSB 0
`define SYSCON_EXIT_CODE_MSB 31
`define SYSCON_EXIT_CODE_LSB 16

// UART: Serial transmitter: 8 data bits, no parity, 1 stop bit. Offsets without a register read as zero and ignore writes.
`define UART_BASE 32'h10000000
`define UART_SIZE 32'h00001000
`define UART_DATA_OFFSET 32'h00000000
`define UART_DATA_BYTE_MSB 7
`define UART_DATA_BYTE_LSB 0
`define UART_STATUS_OFFSET 32'h00000004
`define UART_STATUS_TX_READY_MSB 0
`define UART_STATUS_TX_READY_LSB 0

// DMA: Direct memory access engine: copies bytes within RAM. Offsets without a register read as zero and ignore writes.
`define DMA_BASE 32'h10001000
`define DMA_SIZE 32'h00001000
`define DMA_SRC_OFFSET 32'h00000000
`define DMA_SRC_ADDR_MSB 31
`define DMA_SRC_ADDR_LSB 0
`define DMA_DST_OFFSET 32'h00000004
`define DMA_DST_ADDR_MSB 31
`define DMA_DST_ADDR_LSB 0
`define DMA_LEN_OFFSET 32'h00000008
`define DMA_LEN_BYTES_MSB 31
`define DMA_LEN_BYTES_LSB 0
`define DMA_CTRL_OFFSET 32'h0000000C
`define DMA_CTRL_START_MSB 0
`define DMA_CTRL_START_LSB 0
`define DMA_CTRL_IRQ_EN_MSB 1
`define DMA_CTRL_IRQ_EN_LSB 1
`define DMA_STATUS_OFFSET 32'h00000010
`define DMA_STATUS_BUSY_MSB 0
`define DMA_STATUS_BUSY_LSB 0
`define DMA_STATUS_DONE_MSB 1
`define DMA_STATUS_DONE_LSB 1
`define DMA_STATUS_ERROR_MSB 2
`define DMA_STATUS_ERROR_LSB 2
`define DMA_STATUS_IRQ_MSB 3
`define DMA_STATUS_IRQ_LSB 3

`endif
