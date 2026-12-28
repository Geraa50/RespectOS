#include "image.h"
#include "hal/context.h"
#include "hal/early.h"
#include "graphics/splash.h"
#include "arch/xtensa/watchdog.h"

extern const uint8_t image_start[], image_end[];
#if defined(CARDKB2_DIAG) || defined(CARDKB2_POWER)
extern int sticks3_grove_enable(int *before, int *after);
#endif

static void kernel_marker(void)
{
    early_puts("RespectOS: kernel entered\r\n");
}

static void hex(char *dest, uint32_t n)
{
    for (int i = 7; i >= 0; --i, n >>= 4)
        dest[i] = "0123456789abcdef"[n & 15];
}

static void sample(uint32_t switches, uint32_t first, uint32_t second)
{
    static char line[] = "T02 00000000 00000000 00000000\r\n";
    hex(line + 4, switches);
    hex(line + 13, first);
    hex(line + 22, second);
    early_puts(line);
}

static void memory(uint32_t cycles, uint32_t peak, uint32_t remaining, uint32_t largest)
{
    static char line[] = "HEAP 00000000 00000000 00000000 00000000\r\n";
    hex(line + 5, cycles);
    hex(line + 14, peak);
    hex(line + 23, remaining);
    hex(line + 32, largest);
    early_puts(line);
}

static char boot_line[] = "PRO 00000000 TG0 00000000 RTC 00000000 HZ 00000000\r\n";
static char lcd_line[] = "PRO 00000000 TG0 00000000 RTC 00000000 HZ 00000000\r\n";

static void diagnostic(char *line)
{
    hex(line + 4, *(volatile uint32_t *)0x60008038 & 63u);
    hex(line + 17, *(volatile uint32_t *)0x6001f048);
    hex(line + 30, *(volatile uint32_t *)0x60008098);
    hex(line + 42, cpu_hz());
}

static int splash(void)
{
    struct mono_frame frame;
    early_puts(boot_line);
    if (!display_init()) {
        early_puts("LCD: M5PM1 error\r\n");
        return 0;
    }
    diagnostic(lcd_line);
    early_puts(lcd_line);
    splash_render(&frame);
    display_present(&frame);
    early_puts("LCD: 240x135 sent\r\n");
#ifdef CARDKB2_DIAG
    int before, after;
    int ok = sticks3_grove_enable(&before, &after);
    static char grove_line[] = "Grove PWR_CFG register before=???????? after=????????\r\n";
    volatile char *fields = grove_line;
    for (unsigned i = 0; i < 8; ++i) {
        fields[30 + i] = '?';
        fields[45 + i] = '?';
    }
    if (before >= 0) hex(grove_line + 30, (uint32_t)before);
    if (after >= 0) hex(grove_line + 45, (uint32_t)after);
    early_puts(grove_line);
    early_puts(ok ? "Grove PWR_CFG verified (not voltage)\r\n" :
                    "Grove PWR_CFG error (not voltage)\r\n");
#elif defined(CARDKB2_POWER)
    int before, after;
    (void)sticks3_grove_enable(&before, &after);
#endif
    return 1;
}

void boot_main(void)
{
    struct image img;
    tg0_feed();
    early_puts("RespectOS: stage2 v1\r\n");
    size_t length = (uintptr_t)image_end - (uintptr_t)image_start;
    if (!decode_image(image_start, length, 0x403b0000, 0x403cc000, &img)) {
        early_puts("RSK1 rejected\r\n");
        return;
    }
    volatile uint32_t *iram = (volatile uint32_t *)img.load;
    const uint32_t *words = (const uint32_t *)(image_start + HEADER_SIZE);
    for (unsigned i = 0; i < img.size / 4; ++i) iram[i] = words[i];
    __asm__ volatile("memw; isync" ::: "memory");
    diagnostic(boot_line);
    tg0_takeover();
    static char line[] = "00000000-00000000 entry=00000000\r\n";
    hex(line, img.load);
    hex(line + 9, img.load + img.size);
    hex(line + 24, img.entry);
    early_puts(line);
    buttons_init();
    static const struct early_console console = {
        kernel_marker, sample, memory, splash, early_getc, early_puts, display_rows, buttons_read,
#ifdef RESPECT_STUDIO_S01
        early_usb_packet,
#endif
    };
    ((void (*)(const struct early_console *))img.entry)(&console);
}
