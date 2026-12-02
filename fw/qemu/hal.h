#ifndef HAL_H
#define HAL_H
#include <stdint.h>

#define UART0_BASE   0x10000000u
#define SYSCON_BASE  0x00100000u
#define CLINT_BASE   0x02000000u
#define MTIMECMP_LO  (CLINT_BASE + 0x4000u)
#define MTIMECMP_HI  (CLINT_BASE + 0x4004u)
#define MTIME_LO     (CLINT_BASE + 0xBFF8u)
#define MTIME_HI     (CLINT_BASE + 0xBFFCu)
#define TIMER_HZ     10000000u

#define REG32(a) (*(volatile uint32_t *)(a))
#define REG8(a)  (*(volatile uint8_t  *)(a))

#define csr_read(name) ({ uint32_t _v; __asm__ volatile("csrr %0, " #name : "=r"(_v)); _v; })
#define csr_write(name, val) __asm__ volatile("csrw " #name ", %0" :: "r"(val))
#define csr_set(name, val)   __asm__ volatile("csrs " #name ", %0" :: "r"(val))
#define csr_clear(name, val) __asm__ volatile("csrc " #name ", %0" :: "r"(val))

/* ---- hardware abstraction layer: what fw/common needs from a platform ---- */
#define PLATFORM_NAME "qemu"

/* QEMU's emulated serial port is always ready, so no status polling. */
static inline void uart_putc(char c) { REG8(UART0_BASE) = (uint8_t)c; }

/* code 0 = pass, nonzero = fail (becomes QEMU's exit status) */
static inline void sim_exit(int code) {
    REG32(SYSCON_BASE) = code == 0 ? 0x5555u : (((uint32_t)code << 16) | 0x3333u);
    while (1) {}
}

/* 64-bit read from two 32-bit halves; retry if the high half changed */
static inline uint64_t mtime_read(void) {
    uint32_t hi, lo, hi2;
    do {
        hi  = REG32(MTIME_HI);
        lo  = REG32(MTIME_LO);
        hi2 = REG32(MTIME_HI);
    } while (hi != hi2);
    return ((uint64_t)hi << 32) | lo;
}

/* write high=max first so no spurious interrupt fires mid-update */
static inline void mtimecmp_write(uint64_t v) {
    REG32(MTIMECMP_HI) = 0xFFFFFFFFu;
    REG32(MTIMECMP_LO) = (uint32_t)v;
    REG32(MTIMECMP_HI) = (uint32_t)(v >> 32);
}
#endif
