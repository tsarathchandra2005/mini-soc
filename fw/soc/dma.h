#ifndef DMA_H
#define DMA_H
#include <hal.h>

/* Register addresses (DMA_SRC, DMA_DST, DMA_LEN, DMA_CTRL, DMA_STATUS) and field
 * masks (DMA_CTRL_START_MASK, DMA_STATUS_DONE_MASK, ...) come from the generated
 * regs.h, which hal.h includes. These shorter names keep the tests readable. */
#define DMA_CTRL_START   DMA_CTRL_START_MASK
#define DMA_CTRL_IRQ_EN  DMA_CTRL_IRQ_EN_MASK
#define DMA_ST_BUSY      DMA_STATUS_BUSY_MASK
#define DMA_ST_DONE      DMA_STATUS_DONE_MASK
#define DMA_ST_ERROR     DMA_STATUS_ERROR_MASK
#define DMA_ST_IRQ       DMA_STATUS_IRQ_MASK

/* Stops the compiler moving ordinary memory accesses across this point. */
#define MEM_BARRIER() __asm__ volatile("" ::: "memory")

static inline void dma_clear_flags(void) {
    REG32(DMA_STATUS) = DMA_ST_DONE | DMA_ST_ERROR;   /* write-one-to-clear */
}

/* Returns 1 if the engine became idle, 0 on timeout. */
static inline int dma_wait_idle(uint32_t max_polls) {
    while (max_polls--) {
        if (!(REG32(DMA_STATUS) & DMA_ST_BUSY)) return 1;
    }
    return 0;
}

/* Program, start, wait, and return the final STATUS value. */
static inline uint32_t dma_run(uint32_t src, uint32_t dst, uint32_t len) {
    REG32(DMA_SRC) = src;
    REG32(DMA_DST) = dst;
    REG32(DMA_LEN) = len;
    dma_clear_flags();
    MEM_BARRIER();
    REG32(DMA_CTRL) = DMA_CTRL_START;
    dma_wait_idle(200000);
    MEM_BARRIER();
    return REG32(DMA_STATUS);
}

static inline uint32_t dma_copy(const void *src, void *dst, uint32_t len) {
    return dma_run((uint32_t)(uintptr_t)src, (uint32_t)(uintptr_t)dst, len);
}
#endif
