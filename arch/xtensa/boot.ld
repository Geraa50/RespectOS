ENTRY(_start)
_stack_top = 0x3fc98000;
MEMORY {
    code (rx) : ORIGIN = 0x40378000, LENGTH = 32K
    data (rw) : ORIGIN = 0x3fc90000, LENGTH = 24K
}
SECTIONS {
    .text : { *(.literal* .start.literal) *(.start) *(.text*) . = ALIGN(4); } > code
    .data : {
        *(.rodata* .data*)
        . = ALIGN(4);
        image_start = .;
        *(.payload)
        image_end = .;
    } > data
    .bss : { *(.bss* COMMON) } > data
    ASSERT(SIZEOF(.bss) == 0, "boot BSS not initialized")
}
