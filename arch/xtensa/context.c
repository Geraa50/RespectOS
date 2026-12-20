#include <stdint.h>
#include "frame.h"
#include "hal/context.h"

void *cpu_context(void *stack, size_t size, void (*entry)(void))
{
    uint32_t *frame = (uint32_t *)((uint8_t *)stack + size - FRAME_SIZE);
    for (unsigned i = 0; i < FRAME_SIZE / 4; ++i) frame[i] = 0;
    frame[PC_OFFSET / 4] = (uintptr_t)entry;
    frame[PS_OFFSET / 4] = 2;  /* call0, only level 3 and above */
    return frame;
}
