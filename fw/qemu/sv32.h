/* Day 13: Sv32 virtual memory on QEMU (supervisor mode only; PicoRV32 has no
 * memory-management unit, so these helpers and their tests are QEMU-only).
 *
 * Sv32 in one paragraph: a 32-bit virtual address is split into
 *     VPN[1] (bits 31:22) | VPN[0] (bits 21:12) | offset (bits 11:0).
 * satp points to a root table of 1024 four-byte page-table entries (PTEs),
 * indexed by VPN[1]. An entry is either a leaf (R, W or X set), which maps a
 * whole 4 MiB "megapage", or a pointer (only V set) to a second-level table,
 * indexed by VPN[0], whose leaves map 4 KiB pages. Translation applies in
 * supervisor and user mode only; machine mode always uses physical addresses.
 */
#ifndef SV32_H
#define SV32_H
#include "hal.h"

/* page-table entry bits */
#define PTE_V  (1u << 0)     /* valid */
#define PTE_R  (1u << 1)     /* readable */
#define PTE_W  (1u << 2)     /* writable */
#define PTE_X  (1u << 3)     /* executable */
#define PTE_U  (1u << 4)     /* user page: supervisor may access it only with SUM */
#define PTE_A  (1u << 6)     /* accessed */
#define PTE_D  (1u << 7)     /* dirty */

#define PAGE_SIZE      4096u
#define MEGAPAGE_SIZE  (4u << 20)
#define VPN1(va)       ((uint32_t)(va) >> 22)
#define VPN0(va)       (((uint32_t)(va) >> 12) & 0x3FFu)

#define SATP_MODE_SV32 (1u << 31)
#define MSTATUS_MPP    (3u << 11)
#define MSTATUS_MPP_S  (1u << 11)
#define MSTATUS_SUM    (1u << 18)  /* supervisor may access user pages */

typedef uint32_t page_table_t[1024] __attribute__((aligned(PAGE_SIZE)));

/* A PTE holds the physical page number (physical address >> 12) in bits 31:10. */
static inline uint32_t pte_make(uint32_t pa, uint32_t flags) { return ((pa >> 12) << 10) | flags; }

/* Leaves get A and D set in advance: a processor may otherwise raise a page
 * fault on first access instead of setting them itself (both are allowed). */
static inline void map_megapage(uint32_t *root, uint32_t va, uint32_t pa, uint32_t rwxu) {
    root[VPN1(va)] = pte_make(pa, rwxu | PTE_V | PTE_A | PTE_D);
}

/* A pointer entry: V only. R = W = X = 0 is what makes it a pointer, not a leaf. */
static inline void map_table(uint32_t *root, uint32_t va, uint32_t *table) {
    root[VPN1(va)] = pte_make((uint32_t)(uintptr_t)table, PTE_V);
}

static inline void map_page(uint32_t *table, uint32_t va, const void *pa, uint32_t rwxu) {
    table[VPN0(va)] = pte_make((uint32_t)(uintptr_t)pa, rwxu | PTE_V | PTE_A | PTE_D);
}

/* The processor may cache translations (a translation lookaside buffer).
 * sfence.vma tells it to forget them after the tables in memory changed. */
static inline void sfence_vma(void) { __asm__ volatile("sfence.vma" ::: "memory"); }

static inline void satp_enable(uint32_t *root) {
    csr_write(satp, SATP_MODE_SV32 | ((uint32_t)(uintptr_t)root >> 12));
    sfence_vma();
}

static inline void satp_disable(void) {
    csr_write(satp, 0u);
    sfence_vma();
}

/* Physical memory protection: when it is implemented and no entry matches,
 * supervisor-mode accesses fail. One entry, naturally aligned power of two
 * (NAPOT) with an all-ones address, covers the whole address space with R W X. */
static inline void pmp_allow_all(void) {
    csr_write(pmpaddr0, 0xFFFFFFFFu);
    csr_write(pmpcfg0, 0x1Fu);            /* R=1 W=2 X=4, A=NAPOT (3 << 3) */
}

/* Drop from machine mode to supervisor mode and continue at the next line:
 * mret "returns" to mepc in the privilege mode held in mstatus.MPP. */
static inline void enter_smode(void) {
    csr_clear(mstatus, MSTATUS_MPP);
    csr_set(mstatus, MSTATUS_MPP_S);
    __asm__ volatile("la t0, 1f\n\tcsrw mepc, t0\n\tmret\n1:" ::: "t0", "memory");
}

/* Back to machine mode: an ecall from supervisor mode (mcause 9) traps to the
 * machine-mode handler, which sets MPP to machine before its mret. */
static inline void leave_smode(void) { __asm__ volatile("ecall" ::: "memory"); }

#endif
