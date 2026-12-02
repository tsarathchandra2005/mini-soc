#ifndef HAL_H
#define HAL_H
/* Host platform: runs the test framework as an ordinary Linux program,
 * so the framework itself can be tested in seconds without any simulator. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define PLATFORM_NAME "host"

static inline void uart_putc(char c) { putchar(c); }

static inline void sim_exit(int code) {
    fflush(stdout);
    exit(code);
}
#endif
