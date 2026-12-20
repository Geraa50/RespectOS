#include <stdint.h>
#include "hal/early.h"

static volatile uint32_t *const ep = (volatile uint32_t *)0x60038000;

int early_getc(void)
{
    return ep[1] & 4 ? (int)(ep[0] & 255) : -1;
}

void early_puts(const char *text)
{
    while (*text) {
        unsigned timeout = 1000000;
        while (!(ep[1] & 2)) if (!--timeout) return;
        for (unsigned n = 0; n < 63 && *text; ++n) ep[0] = (uint8_t)*text++;
        ep[1] = 1;
    }
}
