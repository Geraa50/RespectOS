#pragma once

#include <stdint.h>

#define TG0_WDT_BASE 0x6001F000u
#define TG0_WDT_FEED_OFFSET 0x60u
#define TG0_WDT_WPROTECT_OFFSET 0x64u
#define TG0_WDT_WPROTECT_KEY 0x50D83AA1u

#define TG0_WDT_REG32(offset) \
    (*(volatile uint32_t *)(TG0_WDT_BASE + (offset)))

static inline void tg0_feed(void)
{
    uint32_t ps;

    __asm__ volatile("memw" ::: "memory");
    /* Single-core: masked interrupts prevent preemption in this sequence. */
    __asm__ volatile("rsil %0, 15\n\trsync" : "=a"(ps) :: "memory");

    TG0_WDT_REG32(TG0_WDT_WPROTECT_OFFSET) = TG0_WDT_WPROTECT_KEY;
    TG0_WDT_REG32(TG0_WDT_FEED_OFFSET) = 1u;
    TG0_WDT_REG32(TG0_WDT_WPROTECT_OFFSET) = 0u;

    __asm__ volatile("memw" ::: "memory");
    __asm__ volatile("wsr %0, ps\n\trsync" :: "a"(ps) : "memory");
}
