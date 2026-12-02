ENTRY(_start)

MEMORY {
    RAM (rwx) : ORIGIN = 0x80000000, LENGTH = 128M
}

SECTIONS {
    .text : { *(.text.init) *(.text*) } > RAM
    .rodata : { *(.rodata*) *(.srodata*) } > RAM
    /* .sdata / .sbss: "small data" sections the RISC-V compiler uses for
     * variables of 8 bytes or less. Day 10: without *(.sbss*) here, small
     * zero variables landed after _bss_end and were never cleared. */
    .data : { *(.data*) *(.sdata*) } > RAM
    .bss : {
        . = ALIGN(4);
        _bss_start = .;
        *(.bss*) *(.sbss*) *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } > RAM
    .stack (NOLOAD) : {
        . = ALIGN(16);
        . += 64K;
        _stack_top = .;
    } > RAM
}
