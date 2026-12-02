# Register map: mini_soc

*Generated from `tools/regs.toml` by `tools/gen_regs.py`. Do not edit.*

Access types: `rw` read-write, `ro` read-only, `wo` write-only (reads 0), `w1c` write one to clear.

## Memory RAM

Base `0x00000000`, size `0x00010000`. 64 KiB program and data memory.

## SYSCON

Simulation control: ends the simulation and reports a result.

Base address `0x00100000`, window size `0x1000`.

| Offset | Register | Reset | Description |
|---|---|---|---|
| 0x00 | EXIT | 0x00000000 | Write 0x5555 to report success, or 0x3333 plus a failure code in the upper half to report failure. |

### SYSCON_EXIT (0x00100000)

| Bits | Field | Access | Reset | Description |
|---|---|---|---|---|
| 31:16 | CODE | wo | 0x0 | Failure code, meaningful only when RESULT is 0x3333. |
| 15:0 | RESULT | wo | 0x0 | 0x5555 means pass, 0x3333 means fail. |

## UART

Serial transmitter: 8 data bits, no parity, 1 stop bit. Offsets without a register read as zero and ignore writes.

Base address `0x10000000`, window size `0x1000`.

| Offset | Register | Reset | Description |
|---|---|---|---|
| 0x00 | DATA | 0x00000000 | Transmit data. A byte written while the transmitter is busy is dropped. |
| 0x04 | STATUS | 0x00000000 | Transmitter status. |

### UART_DATA (0x10000000)

| Bits | Field | Access | Reset | Description |
|---|---|---|---|---|
| 7:0 | BYTE | wo | 0x0 | Byte to transmit. |

### UART_STATUS (0x10000004)

| Bits | Field | Access | Reset | Description |
|---|---|---|---|---|
| 0 | TX_READY | ro | 0x0 | 1 when the transmitter can accept another byte. |

## DMA

Direct memory access engine: copies bytes within RAM. Offsets without a register read as zero and ignore writes.

Base address `0x10001000`, window size `0x1000`.

| Offset | Register | Reset | Description |
|---|---|---|---|
| 0x00 | SRC | 0x00000000 | Source byte address. |
| 0x04 | DST | 0x00000000 | Destination byte address. |
| 0x08 | LEN | 0x00000000 | Number of bytes to copy. |
| 0x0C | CTRL | 0x00000000 | Control. |
| 0x10 | STATUS | 0x00000000 | Status. |

### DMA_SRC (0x10001000)

| Bits | Field | Access | Reset | Description |
|---|---|---|---|---|
| 31:0 | ADDR | rw | 0x0 | Address of the first byte to read. |

### DMA_DST (0x10001004)

| Bits | Field | Access | Reset | Description |
|---|---|---|---|---|
| 31:0 | ADDR | rw | 0x0 | Address of the first byte to write. |

### DMA_LEN (0x10001008)

| Bits | Field | Access | Reset | Description |
|---|---|---|---|---|
| 31:0 | BYTES | rw | 0x0 | Length in bytes. Zero finishes immediately without bus traffic. |

### DMA_CTRL (0x1000100C)

| Bits | Field | Access | Reset | Description |
|---|---|---|---|---|
| 1 | IRQ_EN | rw | 0x0 | Enable the interrupt line (asserted while STATUS.DONE is set). |
| 0 | START | wo | 0x0 | Write 1 to start a transfer. Starting while busy sets STATUS.ERROR. |

### DMA_STATUS (0x10001010)

| Bits | Field | Access | Reset | Description |
|---|---|---|---|---|
| 3 | IRQ | ro | 0x0 | Mirror of the interrupt line (IRQ_EN and DONE). |
| 2 | ERROR | w1c | 0x0 | Set on a rejected start or a bus error. Write 1 to clear. |
| 1 | DONE | w1c | 0x0 | Set when a transfer finishes. Write 1 to clear. |
| 0 | BUSY | ro | 0x0 | 1 while a transfer is running. |
