#include <stdint.h>
#include "hal/context.h"

uint32_t cpu_hz(void)
{
    uint32_t config = *(volatile uint32_t *)0x600c0060;
    unsigned source = (config >> 10) & 3;
    if (source == 0) return 40000000u / ((config & 1023) + 1);
    if (source == 1) {
        unsigned period = *(volatile uint32_t *)0x600c0010 & 3;
        if (period < 3) return 80000000u * (period + 1);
    }
    return 0;
}
