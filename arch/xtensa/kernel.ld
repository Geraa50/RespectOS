ENTRY(_start)
_stack_top = 0x3fc9c000;
SECTIONS {
    .text 0x40390000 : {
        *(.start.literal) *(.start)
        . = ALIGN(1024);
        _vectors = .;
        . += 0x1c0;
        *(.level3)
        . = _vectors + 0x400;
        *(.literal*) *(.text*)
        . = ALIGN(4);
    }
    .data : { *(.data* .rodata*) }
    .bss 0x3fc9c000 (NOLOAD) : {
        _bss_start = .;
        *(.bss* COMMON)
        . = ALIGN(4);
        _bss_end = .;
    }
    ASSERT(SIZEOF(.data) == 0, "RSK1 supports text only")
    ASSERT(SIZEOF(.text) <= 0x4000, "kernel exceeds IRAM window")
    ASSERT(_bss_end <= 0x3fca0000, "BSS overlaps kernel IRAM alias")
}
