#include <stdint.h>
#include "hal/early.h"

static volatile uint32_t *const ep = (volatile uint32_t *)0x60038000;
static int first_stall_pending = 1;

static inline uint32_t cycles(void)
{
    uint32_t n;
    __asm__ volatile("rsr.ccount %0" : "=a"(n));
    return n;
}

int early_getc(void)
{
    return ep[1] & 4 ? (int)(ep[0] & 255) : -1;
}

#ifdef RESPECT_STUDIO_S01
unsigned early_usb_packet(const char *data, unsigned length)
{
    if (!length || length > 63 || !(ep[1] & 2)) return 0;
    for (unsigned i = 0; i < length; ++i) ep[0] = (uint8_t)data[i];
    ep[1] = 1;
    return length;
}
#endif

void early_puts(const char *text)
{
    while (*text) {
        uint32_t start = cycles();
        uint32_t timeout = 400000u;
        while (!(ep[1] & 2)) {
            if (first_stall_pending) {
                first_stall_pending = 0;
                timeout = 8000000u;
            }
            if ((uint32_t)(cycles() - start) >= timeout) return;
        }
        for (unsigned n = 0; n < 63 && *text; ++n) ep[0] = (uint8_t)*text++;
        ep[1] = 1;
    }
}
