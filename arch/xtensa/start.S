    .section .start,"ax"
    .literal_position
    .align 4
    .global _start
_start:
    rsil a3, 15
    movi a1, _stack_top
#ifdef KERNEL
    movi a3, _bss_start
    movi a4, _bss_end
    movi a5, 0
1:  bgeu a3, a4, 2f
    s32i a5, a3, 0
    addi a3, a3, 4
    j 1b
2:
#endif
    movi a0, 0
    call0 MAIN
1:  j 1b
