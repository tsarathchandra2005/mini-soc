/*
 * GENERATED FILE - DO NOT EDIT.
 * Source of truth: tools/regs.toml
 * Generator:       tools/gen_regs.py
 */
#ifndef REGS_H
#define REGS_H

#include <stdint.h>

/* ---- Memory: RAM. 64 KiB program and data memory. */
#define RAM_BASE                           0x00000000u
#define RAM_SIZE                           0x00010000u
#define RAM_END                            0x00010000u  /* first address after the region */

/* ======== SYSCON: Simulation control: ends the simulation and reports a result. ======== */
#define SYSCON_BASE                        0x00100000u
#define SYSCON_SIZE                        0x00001000u

/* SYSCON_EXIT (offset 0x00): Write 0x5555 to report success, or 0x3333 plus a failure code in the upper half to report failure. */
#define SYSCON_EXIT_OFFSET                 0x00000000u
#define SYSCON_EXIT                        0x00100000u  /* address */
#define SYSCON_EXIT_RESET                  0x00000000u
#define SYSCON_EXIT_RESULT_SHIFT           0u
#define SYSCON_EXIT_RESULT_WIDTH           16u
#define SYSCON_EXIT_RESULT_MASK            0x0000FFFFu  /* wo: 0x5555 means pass, 0x3333 means fail. */
#define SYSCON_EXIT_CODE_SHIFT             16u
#define SYSCON_EXIT_CODE_WIDTH             16u
#define SYSCON_EXIT_CODE_MASK              0xFFFF0000u  /* wo: Failure code, meaningful only when RESULT is 0x3333. */

/* ======== UART: Serial transmitter: 8 data bits, no parity, 1 stop bit. Offsets without a register read as zero and ignore writes. ======== */
#define UART_BASE                          0x10000000u
#define UART_SIZE                          0x00001000u

/* UART_DATA (offset 0x00): Transmit data. A byte written while the transmitter is busy is dropped. */
#define UART_DATA_OFFSET                   0x00000000u
#define UART_DATA                          0x10000000u  /* address */
#define UART_DATA_RESET                    0x00000000u
#define UART_DATA_BYTE_SHIFT               0u
#define UART_DATA_BYTE_WIDTH               8u
#define UART_DATA_BYTE_MASK                0x000000FFu  /* wo: Byte to transmit. */

/* UART_STATUS (offset 0x04): Transmitter status. */
#define UART_STATUS_OFFSET                 0x00000004u
#define UART_STATUS                        0x10000004u  /* address */
#define UART_STATUS_RESET                  0x00000000u
#define UART_STATUS_TX_READY_SHIFT         0u
#define UART_STATUS_TX_READY_WIDTH         1u
#define UART_STATUS_TX_READY_MASK          0x00000001u  /* ro: 1 when the transmitter can accept another byte. */

/* ======== DMA: Direct memory access engine: copies bytes within RAM. Offsets without a register read as zero and ignore writes. ======== */
#define DMA_BASE                           0x10001000u
#define DMA_SIZE                           0x00001000u

/* DMA_SRC (offset 0x00): Source byte address. */
#define DMA_SRC_OFFSET                     0x00000000u
#define DMA_SRC                            0x10001000u  /* address */
#define DMA_SRC_RESET                      0x00000000u
#define DMA_SRC_ADDR_SHIFT                 0u
#define DMA_SRC_ADDR_WIDTH                 32u
#define DMA_SRC_ADDR_MASK                  0xFFFFFFFFu  /* rw: Address of the first byte to read. */

/* DMA_DST (offset 0x04): Destination byte address. */
#define DMA_DST_OFFSET                     0x00000004u
#define DMA_DST                            0x10001004u  /* address */
#define DMA_DST_RESET                      0x00000000u
#define DMA_DST_ADDR_SHIFT                 0u
#define DMA_DST_ADDR_WIDTH                 32u
#define DMA_DST_ADDR_MASK                  0xFFFFFFFFu  /* rw: Address of the first byte to write. */

/* DMA_LEN (offset 0x08): Number of bytes to copy. */
#define DMA_LEN_OFFSET                     0x00000008u
#define DMA_LEN                            0x10001008u  /* address */
#define DMA_LEN_RESET                      0x00000000u
#define DMA_LEN_BYTES_SHIFT                0u
#define DMA_LEN_BYTES_WIDTH                32u
#define DMA_LEN_BYTES_MASK                 0xFFFFFFFFu  /* rw: Length in bytes. Zero finishes immediately without bus traffic. */

/* DMA_CTRL (offset 0x0C): Control. */
#define DMA_CTRL_OFFSET                    0x0000000Cu
#define DMA_CTRL                           0x1000100Cu  /* address */
#define DMA_CTRL_RESET                     0x00000000u
#define DMA_CTRL_START_SHIFT               0u
#define DMA_CTRL_START_WIDTH               1u
#define DMA_CTRL_START_MASK                0x00000001u  /* wo: Write 1 to start a transfer. Starting while busy sets STATUS.ERROR. */
#define DMA_CTRL_IRQ_EN_SHIFT              1u
#define DMA_CTRL_IRQ_EN_WIDTH              1u
#define DMA_CTRL_IRQ_EN_MASK               0x00000002u  /* rw: Enable the interrupt line (asserted while STATUS.DONE is set). */

/* DMA_STATUS (offset 0x10): Status. */
#define DMA_STATUS_OFFSET                  0x00000010u
#define DMA_STATUS                         0x10001010u  /* address */
#define DMA_STATUS_RESET                   0x00000000u
#define DMA_STATUS_BUSY_SHIFT              0u
#define DMA_STATUS_BUSY_WIDTH              1u
#define DMA_STATUS_BUSY_MASK               0x00000001u  /* ro: 1 while a transfer is running. */
#define DMA_STATUS_DONE_SHIFT              1u
#define DMA_STATUS_DONE_WIDTH              1u
#define DMA_STATUS_DONE_MASK               0x00000002u  /* w1c: Set when a transfer finishes. Write 1 to clear. */
#define DMA_STATUS_ERROR_SHIFT             2u
#define DMA_STATUS_ERROR_WIDTH             1u
#define DMA_STATUS_ERROR_MASK              0x00000004u  /* w1c: Set on a rejected start or a bus error. Write 1 to clear. */
#define DMA_STATUS_IRQ_SHIFT               3u
#define DMA_STATUS_IRQ_WIDTH               1u
#define DMA_STATUS_IRQ_MASK                0x00000008u  /* ro: Mirror of the interrupt line (IRQ_EN and DONE). */

/* Helpers. Examples:
 *   REGS_FIELD_GET(status, DMA_STATUS_DONE)
 *   REGS_FIELD_PUT(DMA_CTRL_IRQ_EN, 1)
 */
#define REGS_FIELD_GET(value, name) ((((uint32_t)(value)) & name##_MASK) >> name##_SHIFT)
#define REGS_FIELD_PUT(name, v)     ((((uint32_t)(v)) << name##_SHIFT) & name##_MASK)

#endif /* REGS_H */
