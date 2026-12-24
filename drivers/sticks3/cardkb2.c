#include "hal/cardkb2.h"
#include <stdint.h>

#define REG(addr) (*(volatile uint32_t *)(uintptr_t)(addr))
#define GPIO(off) REG(0x60004000u + (off))
#define BIT(pin) (1u << (pin))

enum { SDA = 9, SCL = 10 };
static uint32_t ticks_per_us;

static uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile("rsr.ccount %0" : "=a"(value));
    return value;
}

static void delay_us(unsigned us)
{
    uint32_t start = cycles();
    while ((uint32_t)(cycles() - start) < us * ticks_per_us) {}
}

static void line(unsigned pin, int release)
{
    GPIO(release ? 0x28 : 0x24) = BIT(pin);
}

static int raise_clock(void)
{
    line(SCL, 1);
    uint32_t start = cycles();
    while (!(GPIO(0x3c) & BIT(SCL))) {
        if ((uint32_t)(cycles() - start) >= 1000u * ticks_per_us)
            return -1;
    }
    delay_us(5);
    return 0;
}

static int clock_bit(int release)
{
    line(SDA, release);
    delay_us(5);
    if (raise_clock() < 0) return -1;
    int bit = !!(GPIO(0x3c) & BIT(SDA));
    line(SCL, 0);
    return bit;
}

static int stop(void)
{
    line(SCL, 0);
    line(SDA, 0);
    delay_us(5);
    int ok = raise_clock();
    line(SDA, 1);
    delay_us(5);
    if (!(GPIO(0x3c) & BIT(SDA))) ok = -1;
    line(SCL, 1);
    line(SDA, 1);
    return ok;
}

void cardkb2_init(unsigned cycles_per_us)
{
    ticks_per_us = 0;
    GPIO(0x28) = BIT(SDA) | BIT(SCL);
    GPIO(0x0c) = BIT(SDA) | BIT(SCL);
    for (unsigned pin = SDA; pin <= SCL; ++pin) {
        REG(0x60009004u + 4u * pin) = (1u << 12) | (2u << 10) | (1u << 9);
        GPIO(0x554u + 4u * pin) = (1u << 10) | 256u;
    }
    if (cycles_per_us && cycles_per_us <= 1000u)
        ticks_per_us = cycles_per_us;
}

int cardkb2_read(void)
{
    if (!ticks_per_us) return -1;
    line(SDA, 1);
    if (raise_clock() < 0) goto busy;
    if (!(GPIO(0x3c) & BIT(SDA))) goto busy;
    line(SDA, 0);
    delay_us(5);
    line(SCL, 0);

    for (unsigned mask = 0x80; mask; mask >>= 1) {
        if (clock_bit(((0x5fu << 1) | 1u) & mask) < 0) goto error;
    }
    if (clock_bit(1) != 0) goto error;

    int value = 0;
    for (unsigned i = 0; i < 8; ++i) {
        int bit = clock_bit(1);
        if (bit < 0) goto error;
        value = (value << 1) | bit;
    }
    if (clock_bit(1) != 1) goto error;
    return stop() < 0 ? -1 : value;

error:
    stop();
    return -1;

busy:
    line(SCL, 1);
    line(SDA, 1);
    return -1;
}
