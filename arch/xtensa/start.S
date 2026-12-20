    .section .start,"ax"
    .literal_position
    .align 4
    .global _start
_start:
    rsil a3, 15
    movi a1, _stack_top
    movi a0, 0
    call0 MAIN
1:  j 1b
