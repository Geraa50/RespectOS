#include "frame.h"
#include <xtensa/config/core-isa.h>
#if XCHAL_TIMER1_INTERRUPT != 15 || XCHAL_INT15_LEVEL != 3 || XCHAL_INTLEVEL3_VECOFS != 0x1c0
#error Unexpected Xtensa timer configuration
#endif

    .section .level3,"ax"
    .global level3_vector
level3_vector:
    j tick

    .text
    .align 4
    .global cpu_start
cpu_start:
    movi a3, _vectors
    wsr a3, vecbase
    movi a3, (1 << XCHAL_TIMER1_INTERRUPT)
    wsr a3, intenable
    rsync
    j resume

    .align 4
tick:
    addi a1, a1, -FRAME_SIZE
    s32i a0, a1, 0
    .irp n,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    s32i a\n, a1, (4 * \n)
    .endr
    .macro save reg, off
    rsr a2, \reg
    s32i a2, a1, \off
    .endm
    save epc3, PC_OFFSET
    save eps3, PS_OFFSET
    save sar, SAR_OFFSET
    save lbeg, LBEG_OFFSET
    save lend, LEND_OFFSET
    save lcount, LCOUNT_OFFSET
    mov a2, a1
    call0 kernel_tick

resume:
    mov a1, a2
    rsr a2, ccount
    movi a3, 400000
    add a2, a2, a3
    wsr a2, ccompare1
    .macro restore reg, off
    l32i a2, a1, \off
    wsr a2, \reg
    .endm
    restore epc3, PC_OFFSET
    restore eps3, PS_OFFSET
    restore sar, SAR_OFFSET
    restore lbeg, LBEG_OFFSET
    restore lend, LEND_OFFSET
    restore lcount, LCOUNT_OFFSET
    rsync
    .irp n,0,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    l32i a\n, a1, (4 * \n)
    .endr
    addi a1, a1, FRAME_SIZE
    rfi 3
