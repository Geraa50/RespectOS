#include <stdint.h>
#include "hal/early.h"

/* ESP32-S3 USB Serial/JTAG, one short line per packet. */
void early_puts(const char *text)
{
    volatile uint32_t *ep = (volatile uint32_t *)0x60038000;
    for (unsigned timeout = 1000000; timeout; --timeout) {
        if (!(ep[1] & 2)) continue;
        while (*text) ep[0] = (uint8_t)*text++;
        ep[1] = 1;
        return;
    }
}
