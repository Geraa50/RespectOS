#include "hal/cardkb2.h"
#include <stdint.h>

#ifndef REG
#define REG(addr) (*(volatile uint32_t *)(uintptr_t)(addr))
#endif
#define GPIO(off) REG(0x60004000u + (off))
#define BIT(pin) (1u << (pin))

#ifdef RESPECT_STUDIO_S01
#define READ_ERROR(stage) CARDKB2_ERR_##stage
#define RECORD_ERROR(stage) (error = READ_ERROR(stage))
#define FAILED_READ(error) (error)
#else
#define READ_ERROR(stage) (-1)
#define RECORD_ERROR(stage) ((void)0)
#define FAILED_READ(error) (-1)
#endif

enum { SDA = 9, SCL = 10 };
static uint32_t ticks_per_us;

#ifndef CARDKB2_CYCLES
static uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile("rsr.ccount %0" : "=a"(value));
    return value;
}
#define CARDKB2_CYCLES() cycles()
#endif

static void delay_us(unsigned us)
{
    uint32_t start = CARDKB2_CYCLES();
    while ((uint32_t)(CARDKB2_CYCLES() - start) < us * ticks_per_us) {}
}

static void line(unsigned pin, int release)
{
    GPIO(release ? 0x28 : 0x24) = BIT(pin);
}

static int raise_clock(void)
{
    line(SCL, 1);
    uint32_t start = CARDKB2_CYCLES();
    while (!(GPIO(0x3c) & BIT(SCL))) {
        if ((uint32_t)(CARDKB2_CYCLES() - start) >= 1000u * ticks_per_us)
            return READ_ERROR(SCL);
    }
    delay_us(5);
    return 0;
}

static int clock_bit(int release)
{
    line(SDA, release);
    delay_us(5);
    if (raise_clock() < 0) return READ_ERROR(SCL);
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
    if (!(GPIO(0x3c) & BIT(SDA))) {
#ifdef RESPECT_STUDIO_S01
        if (!ok) ok = READ_ERROR(STOP);
#else
        ok = -1;
#endif
    }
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
    if (!ticks_per_us) return READ_ERROR(INIT);
#ifdef RESPECT_STUDIO_S01
    int error = READ_ERROR(SCL);
#endif
    line(SDA, 1);
    if (raise_clock() < 0) goto busy;
    if (!(GPIO(0x3c) & BIT(SDA))) {
        RECORD_ERROR(SDA);
        goto busy;
    }
    line(SDA, 0);
    delay_us(5);
    line(SCL, 0);

    for (unsigned mask = 0x80; mask; mask >>= 1) {
        if (clock_bit(((0x5fu << 1) | 1u) & mask) < 0) goto failed;
    }
    int ack = clock_bit(1);
    if (ack != 0) {
        if (ack > 0) RECORD_ERROR(NACK);
        goto failed;
    }

    int value = 0;
    for (unsigned i = 0; i < 8; ++i) {
        int bit = clock_bit(1);
        if (bit < 0) goto failed;
        value = (value << 1) | bit;
    }
    int release = clock_bit(1);
    if (release != 1) {
        if (release == 0) RECORD_ERROR(RELEASE);
        goto failed;
    }
    int stopped = stop();
    return stopped < 0 ? FAILED_READ(stopped) : value;

failed:
    /* A cleanup STOP must not hide the original failure. */
    stop();
    return FAILED_READ(error);

busy:
    line(SCL, 1);
    line(SDA, 1);
    return FAILED_READ(error);
}

#ifdef RESPECT_STUDIO_S01
enum { CLEAR_BUDGET_US = 1000, CLEAR_HOLD_US = 5, CLEAR_MAX_PULSES = 9 };

static int clear_time_left(uint32_t start, uint32_t now)
{
    return now - start < CLEAR_BUDGET_US * ticks_per_us;
}

static int clear_hold(uint32_t start)
{
    uint32_t edge = CARDKB2_CYCLES(), now;
    do {
        now = CARDKB2_CYCLES();
        if (!clear_time_left(start, now)) return 0;
    } while (now - edge < CLEAR_HOLD_US * ticks_per_us);
    return 1;
}

static int clear_raise_clock(uint32_t start)
{
    line(SCL, 1);
    while (!(GPIO(0x3c) & BIT(SCL))) {
        if (!clear_time_left(start, CARDKB2_CYCLES())) return 0;
    }
    return clear_hold(start) && (GPIO(0x3c) & BIT(SCL));
}

enum cardkb2_clear_result cardkb2_bus_clear(void)
{
    const uint32_t bus = BIT(SCL) | BIT(SDA);
    uint32_t start = CARDKB2_CYCLES();
    enum cardkb2_clear_result result = CARDKB2_CLEAR_SKIPPED;
    GPIO(0x28) = bus;
    if (!ticks_per_us || (GPIO(0x3c) & bus) != BIT(SCL) ||
        !clear_time_left(start, CARDKB2_CYCLES())) goto done;

    result = CARDKB2_CLEAR_FAILED;
    for (unsigned i = 0; i < CLEAR_MAX_PULSES; ++i) {
        if (!clear_time_left(start, CARDKB2_CYCLES())) goto done;
        line(SCL, 0);
        if (!clear_hold(start) || !clear_raise_clock(start)) goto done;
        uint32_t levels = GPIO(0x3c);
        if (!(levels & BIT(SCL))) goto done;
        if (levels & BIT(SDA)) {
            /* Pull SDA low only with SCL low, then release it with SCL high. */
            if (!clear_time_left(start, CARDKB2_CYCLES())) goto done;
            line(SCL, 0);
            line(SDA, 0);
            if (!clear_hold(start) || !clear_raise_clock(start)) goto done;
            line(SDA, 1);
            if (clear_hold(start) && (GPIO(0x3c) & bus) == bus)
                result = CARDKB2_CLEAR_DONE;
            break;
        }
    }
done:
    GPIO(0x28) = bus;
    return result;
}
#endif
