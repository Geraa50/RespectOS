#pragma once

#include <stdint.h>

#define TG0_WDT_BASE 0x6001F000u
#define TG0_WDT_CONFIG0_OFFSET 0x48u
#define TG0_WDT_CONFIG1_OFFSET 0x4Cu
#define TG0_WDT_CONFIG2_OFFSET 0x50u
#define TG0_WDT_FEED_OFFSET 0x60u
#define TG0_WDT_WPROTECT_OFFSET 0x64u
#define TG0_WDT_WPROTECT_KEY 0x50D83AA1u

#define TG0_WDT_CONFIG0_ENABLE_BIT (1u << 31)
#define TG0_WDT_CONFIG0_STAGE0_MASK (3u << 29)
#define TG0_WDT_CONFIG0_STAGE0_RESET_SYSTEM (3u << 29)
#define TG0_WDT_CONFIG0_FLASHBOOT_BIT (1u << 14)
#define TG0_WDT_CONFIG1_PRESCALER_80 (80u << 16)
#define TG0_WDT_STAGE0_HOLD 2000000u

#define RTC_WDT_BASE 0x60008000u
#define RTC_WDT_CONFIG0_OFFSET 0x98u
#define RTC_WDT_WPROTECT_OFFSET 0xB0u
#define RTC_WDT_SWD_CONFIG_OFFSET 0xB4u
#define RTC_WDT_SWD_WPROTECT_OFFSET 0xB8u
#define RTC_WDT_CONFIG0_FLASHBOOT_BIT (1u << 12)
#define RTC_WDT_SWD_AUTO_FEED_BIT (1u << 31)
#define RTC_WDT_WPROTECT_KEY 0x50D83AA1u
#define RTC_WDT_SWD_WPROTECT_KEY 0x8F1D312Au

#define TG0_WDT_REG32(offset) \
    (*(volatile uint32_t *)(TG0_WDT_BASE + (offset)))
#define RTC_WDT_REG32(offset) \
    (*(volatile uint32_t *)(RTC_WDT_BASE + (offset)))

static inline void tg0_takeover(void)
{
    uint32_t cfg0;
    uint32_t cfg1;

    /*
     * Only take over a TG0 watchdog left in flashboot mode by the previous
     * image. Reprogram the ordinary watchdog before scheduling so it can be
     * fed normally, without changing any other register or disabling it.
     */
    cfg0 = TG0_WDT_REG32(TG0_WDT_CONFIG0_OFFSET);
    if ((cfg0 & TG0_WDT_CONFIG0_FLASHBOOT_BIT) == 0u) {
        return;
    }

    TG0_WDT_REG32(TG0_WDT_WPROTECT_OFFSET) = TG0_WDT_WPROTECT_KEY;

    cfg1 = TG0_WDT_REG32(TG0_WDT_CONFIG1_OFFSET);
    TG0_WDT_REG32(TG0_WDT_CONFIG1_OFFSET) =
        (cfg1 & 0xFFFFu) | TG0_WDT_CONFIG1_PRESCALER_80;

    TG0_WDT_REG32(TG0_WDT_CONFIG2_OFFSET) = TG0_WDT_STAGE0_HOLD;

    TG0_WDT_REG32(TG0_WDT_FEED_OFFSET) = 1u;

    /* Single CONFIG0 write: enable, stage-0 reset, clear flashboot. */
    cfg0 &= ~TG0_WDT_CONFIG0_FLASHBOOT_BIT;
    cfg0 |= TG0_WDT_CONFIG0_ENABLE_BIT |
            TG0_WDT_CONFIG0_STAGE0_RESET_SYSTEM;
    TG0_WDT_REG32(TG0_WDT_CONFIG0_OFFSET) = cfg0;

    TG0_WDT_REG32(TG0_WDT_FEED_OFFSET) = 1u;
    TG0_WDT_REG32(TG0_WDT_WPROTECT_OFFSET) = 0u;

    __asm__ volatile("memw" ::: "memory");

    /* Confirm the ordinary watchdog is active before touching RTC flags. */
    cfg0 = TG0_WDT_REG32(TG0_WDT_CONFIG0_OFFSET);
    if ((cfg0 & TG0_WDT_CONFIG0_ENABLE_BIT) == 0u ||
        (cfg0 & TG0_WDT_CONFIG0_STAGE0_MASK) !=
            TG0_WDT_CONFIG0_STAGE0_RESET_SYSTEM) {
        return;
    }

    /*
     * Clear only the RTC watchdog flashboot flag, preserving every other
     * RTC WDTCONFIG0 bit including RTC EN.
     */
    RTC_WDT_REG32(RTC_WDT_WPROTECT_OFFSET) = RTC_WDT_WPROTECT_KEY;
    cfg0 = RTC_WDT_REG32(RTC_WDT_CONFIG0_OFFSET);
    cfg0 &= ~RTC_WDT_CONFIG0_FLASHBOOT_BIT;
    RTC_WDT_REG32(RTC_WDT_CONFIG0_OFFSET) = cfg0;
    RTC_WDT_REG32(RTC_WDT_WPROTECT_OFFSET) = 0u;

    /* Enable Super WDT auto-feed (reset code 0x12), preserving other bits. */
    RTC_WDT_REG32(RTC_WDT_SWD_WPROTECT_OFFSET) = RTC_WDT_SWD_WPROTECT_KEY;
    cfg0 = RTC_WDT_REG32(RTC_WDT_SWD_CONFIG_OFFSET);
    cfg0 |= RTC_WDT_SWD_AUTO_FEED_BIT;
    RTC_WDT_REG32(RTC_WDT_SWD_CONFIG_OFFSET) = cfg0;
    RTC_WDT_REG32(RTC_WDT_SWD_WPROTECT_OFFSET) = 0u;

    __asm__ volatile("memw" ::: "memory");
}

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
