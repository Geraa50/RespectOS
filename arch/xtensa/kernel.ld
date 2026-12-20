ENTRY(_start)
_stack_top = 0x3fc9c000;
SECTIONS {
    .text 0x40390000 : { *(.literal* .start.literal) *(.start) *(.text*) . = ALIGN(4); }
    .data : { *(.data* .rodata* .bss* COMMON) }
    ASSERT(SIZEOF(.data) == 0, "first kernel supports text only")
}
