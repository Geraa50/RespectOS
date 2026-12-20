#include "hal/early.h"

enum { KEY_A = 11, KEY_B = 12 };

void buttons_init(void)
{
    volatile uint32_t *mux = (volatile uint32_t *)0x60009004;
    *(volatile uint32_t *)0x60004028 = (1u << KEY_A) | (1u << KEY_B);
    mux[KEY_A] = mux[KEY_B] = (1u << 12) | (1u << 9) | (1u << 8);
}

unsigned buttons_read(void)
{
    uint32_t pins = *(volatile uint32_t *)0x6000403c;
    return (~pins >> KEY_A) & 3u;
}
