#ifndef PRINT_H
#define PRINT_H
/*
 * Text output shared by every platform (Day 10).
 *
 * Everything here is built on the one character-output function the
 * platform's hal.h provides: uart_putc(). Before Day 10 each platform had its
 * own copy of these functions; now there is exactly one.
 */
#include <stdint.h>
#include <hal.h>

static inline void uart_puts(const char *s) {
    while (*s) uart_putc(*s++);
}

static inline void uart_putdec(uint32_t v) {
    char buf[11];
    int i = 0;
    if (v == 0) { uart_putc('0'); return; }
    while (v) { buf[i++] = (char)('0' + v % 10); v /= 10; }
    while (i) uart_putc(buf[--i]);
}

static inline void uart_puthex(uint32_t v) {
    uart_puts("0x");
    for (int s = 28; s >= 0; s -= 4)
        uart_putc("0123456789abcdef"[(v >> s) & 0xf]);
}
#endif
