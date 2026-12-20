ENTRY(_start)
_stack_top = 0x3fcc0000;
SECTIONS {
    .bss 0x3fc92000 (NOLOAD) : {
        _bss_start = .;
        *(.bss* COMMON)
        . = ALIGN(4);
        _bss_end = .;
    }
    .text 0x403b0000 : {
        *(.start.literal) *(.start)
        . = ALIGN(1024);
        _vectors = .;
        . += 0x1c0;
        KEEP(*(.level3))
        . = _vectors + 0x400;
        *(.literal*) *(.text*)
        . = ALIGN(4);
    }
    .rodata _bss_end : AT(ADDR(.text) + SIZEOF(.text)) {
        _const_start = .;
        *(.rodata* .data*)
        . = ALIGN(4);
        _const_end = .;
    }
    _const_image = LOADADDR(.rodata);
    ASSERT(SIZEOF(.text) + SIZEOF(.rodata) <= 0x1c000, "kernel exceeds IRAM window")
    ASSERT(_bss_end <= _const_start, "BSS overlaps constants")
    ASSERT(_const_end <= 0x3fcbc000, "constants overlap startup stack")
}
