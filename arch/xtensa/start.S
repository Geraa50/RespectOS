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
    movi a3, _const_image
    movi a4, _const_start
    movi a5, _const_end
3:  bgeu a4, a5, 4f
    l32i a6, a3, 0
    s32i a6, a4, 0
    addi a3, a3, 4
    addi a4, a4, 4
    j 3b
4:
#endif
    movi a0, 0
    call0 MAIN
1:  j 1b
