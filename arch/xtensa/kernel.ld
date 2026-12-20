ENTRY(_start)
_stack_top = 0x3fc9c000;
SECTIONS {
    .bss 0x3fc9c000 (NOLOAD) : {
        _bss_start = .;
        *(.bss* COMMON)
        . = ALIGN(4);
        _bss_end = .;
    }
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
    .rodata 0x3fc9e800 : AT(ADDR(.text) + SIZEOF(.text)) {
        _const_start = .;
        *(.rodata*)
        . = ALIGN(4);
        _const_end = .;
    }
    _const_image = LOADADDR(.rodata);
    .data : { *(.data*) }
    ASSERT(SIZEOF(.data) == 0, "initialized writable data unsupported")
    ASSERT(SIZEOF(.text) + SIZEOF(.rodata) <= 0x4000, "kernel exceeds IRAM window")
    ASSERT(_bss_end <= _const_start, "BSS overlaps constants")
    ASSERT(_const_end <= 0x3fca0000, "constants overlap kernel IRAM alias")
}
