#include <stdint.h>
#include "frame.h"
#include "watchdog.h"
#include "hal/context.h"

const char *cpu_platform(void) { return "StickS3 / ESP32-S3"; }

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

uint32_t cpu_cycles(void)
{
    uint32_t n;
    __asm__ volatile("rsr.ccount %0" : "=a"(n));
    return n;
}

_Noreturn void cpu_shutdown(int reboot)
{
    __asm__ volatile("rsil a2, 15; rsync" ::: "a2", "memory");
    if (reboot) {
        volatile uint32_t *options0 = (volatile uint32_t *)0x60008000;
        *options0 |= 1u << 31; /* RTC_CNTL_SW_SYS_RST */
        __asm__ volatile("memw" ::: "memory");
        for (;;) __asm__ volatile("waiti 15");
    }
    uint32_t last = cpu_cycles();
    for (;;) {
        uint32_t now = cpu_cycles();
        if ((uint32_t)(now - last) >= 100000u) {
            last = now;
            tg0_feed();
        }
    }
}

void *cpu_context(void *stack, size_t size, void (*entry)(void))
{
    uint32_t *frame = (uint32_t *)((uint8_t *)stack + size - FRAME_SIZE);
    for (unsigned i = 0; i < FRAME_SIZE / 4; ++i) frame[i] = 0;
    frame[PC_OFFSET / 4] = (uintptr_t)entry;
    frame[PS_OFFSET / 4] = 2;  /* call0, only level 3 and above */
    return frame;
}
