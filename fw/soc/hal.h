#ifndef HAL_H
#define HAL_H
#include <stdint.h>
#include "regs.h"


#define REG32(a) (*(volatile uint32_t *)(a))

/* ---- hardware abstraction layer: what fw/common needs from a platform ---- */
#define PLATFORM_NAME "soc"

static inline void uart_putc(char c) {
    while (!(REG32(UART_STATUS) & UART_STATUS_TX_READY_MASK)) {}      /* wait until transmitter is ready */
    REG32(UART_DATA) = (uint32_t)(uint8_t)c;
}

/* code 0 = pass, nonzero = fail; same values as the QEMU platform */
static inline void sim_exit(int code) {
    REG32(SYSCON_BASE) = code == 0 ? 0x5555u : (((uint32_t)code << 16) | 0x3333u);
    while (1) {}
}
#endif
