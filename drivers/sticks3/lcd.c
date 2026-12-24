#include "hal/display.h"
#include "hal/context.h"
#include "arch/xtensa/watchdog.h"

#define REG(addr) (*(volatile uint32_t *)(addr))
#define GPIO(off) REG(0x60004000u + (off))
#define BIT(pin) (1u << ((pin) & 31))
enum { RESET = 21, BL = 38, MOSI = 39, CLK = 40, CS = 41, DC = 45, SDA = 47, SCL = 48 };

static uint32_t cycles_per_us = 240u;

static inline uint32_t cycles(void)
{
    uint32_t n;
    __asm__ volatile("rsr.ccount %0" : "=a"(n));
    return n;
}

static void delay_us(unsigned us)
{
    while (us) {
        unsigned chunk = us > 10000u ? 10000u : us;
        tg0_feed();
        uint32_t start = cycles();
        while (cycles() - start < chunk * cycles_per_us) {}
        us -= chunk;
    }
}

static void configure(unsigned pin, int input)
{
    REG(0x60009004u + 4 * pin) = (1u << 12) | (2u << 10) | (input << 9);
    GPIO(0x554 + 4 * pin) = (1u << 10) | 256u;
}

/* Open drain: the output latch stays low; release by disabling the driver. */
static void line(unsigned pin, int high)
{
    GPIO(high ? 0x34 : 0x30) = BIT(pin);
    delay_us(5);
}

static int clock_bit(int bit)
{
    line(SDA, bit);
    line(SCL, 1);
    uint32_t start = cycles();
    while (!(GPIO(0x40) & BIT(SCL))) {
        if (cycles() - start > 1000u * cycles_per_us) return -1;
    }
    int value = !!(GPIO(0x40) & BIT(SDA));
    line(SCL, 0);
    return value;
}

static int send(uint8_t byte)
{
    for (unsigned mask = 128; mask; mask >>= 1)
        if (clock_bit(byte & mask) < 0) return 0;
    return !clock_bit(1);
}

static int address(int read)
{
    line(SDA, 1);
    line(SCL, 1);
    if ((GPIO(0x40) & (BIT(SDA) | BIT(SCL))) != (BIT(SDA) | BIT(SCL))) return 0;
    line(SDA, 0);
    line(SCL, 0);
    return send((0x6e << 1) | read);
}

static void stop(void)
{
    line(SDA, 0);
    line(SCL, 1);
    line(SDA, 1);
}

static int pm_read(uint8_t reg)
{
    int ok = address(0) && send(reg) && address(1);
    int value = 0;
    if (ok) {
        for (int i = 0; i < 8; ++i) {
            int bit = clock_bit(1);
            if (bit < 0) { ok = 0; break; }
            value = value * 2 + bit;
        }
        if (ok) ok = clock_bit(1) == 1;
    }
    stop();
    return ok ? value : -1;
}

static int pm_power_bit(uint8_t reg, int mask, int high, int *before, int *after)
{
    int prior = pm_read(reg);
    if (before) *before = prior;
    if (after) *after = -1;
    if (prior < 0) return 0;
    int value = high ? prior | mask : prior & ~mask;
    int ok = 1;
    if (prior != value) {
        ok = address(0) && send(reg) && send(value);
        stop();
    }
    if (!after && (!ok || prior == value)) return ok;
    int result = pm_read(reg);
    if (after) *after = result;
    return ok && result == value;
}

#if defined(CARDKB2_DIAG) || defined(CARDKB2_POWER)
int sticks3_grove_enable(int *before, int *after)
{
    return pm_power_bit(0x06, 8, 1, before, after);
}
#endif

static int lcd_power_bit(uint8_t reg, int high)
{
    return pm_power_bit(reg, 4, high, 0, 0);
}

static void spi(uint8_t byte)
{
    for (unsigned mask = 128; mask; mask >>= 1) {
        GPIO((byte & mask) ? 0x14 : 0x18) = BIT(MOSI);
        GPIO(0x14) = BIT(CLK);
        GPIO(0x18) = BIT(CLK);
    }
}

static void command(uint8_t op)
{
    GPIO(0x18) = BIT(DC);
    spi(op);
    GPIO(0x14) = BIT(DC);
}

int display_init(void)
{
    uint32_t hz = cpu_hz();
    cycles_per_us = hz ? hz / 1000000u + (hz % 1000000u != 0) : 240u;
    GPIO(0x34) = BIT(SCL) | BIT(SDA);
    GPIO(0x18) = BIT(SCL) | BIT(SDA);
    configure(SCL, 1);
    configure(SDA, 1);
    unsigned attempt;
    for (attempt = 0; attempt < 3; ++attempt) {
        delay_us(1000);
        if (pm_read(0) >= 0) break;
    }
    if (attempt == 3) return 0;
    if (!lcd_power_bit(0x16, 0) || !lcd_power_bit(0x10, 1) ||
        !lcd_power_bit(0x13, 0) || !lcd_power_bit(0x11, 1)) return 0;

    GPIO(0x14) = BIT(CS);
    GPIO(0x18) = BIT(BL) | BIT(CLK) | BIT(MOSI) | BIT(DC);
    GPIO(0x0c) = BIT(RESET);
    configure(BL, 0);
    configure(CLK, 0);
    configure(MOSI, 0);
    configure(DC, 0);
    configure(CS, 0);
    configure(RESET, 0);
    GPIO(0x30) = BIT(BL) | BIT(CLK) | BIT(MOSI) | BIT(DC) | BIT(CS);
    GPIO(0x24) = BIT(RESET);
    delay_us(20000);
    GPIO(0x08) = BIT(RESET);
    delay_us(120000);
    GPIO(0x18) = BIT(CS);
    command(0x11);  /* sleep out */
    delay_us(120000);
    command(0x3a); spi(0x55);
    command(0x36); spi(0x60);
    command(0x21);
    command(0x13);
    GPIO(0x14) = BIT(CS);
    return 1;
}

static void word(uint16_t value)
{
    spi(value >> 8);
    spi(value);
}

void display_rows(unsigned y, unsigned count, const uint8_t rows[][SCREEN_W / 8], struct ink colors)
{
    if (!count || y >= SCREEN_H || count > SCREEN_H - y) return;
    GPIO(0x18) = BIT(CS);
    command(0x2a); word(40); word(40 + SCREEN_W - 1);
    command(0x2b); word(53 + y); word(53 + y + count - 1);
    command(0x2c);
    for (unsigned row = 0; row < count; ++row) {
        tg0_feed();
        for (unsigned x = 0; x < SCREEN_W; ++x)
            word(rows[row][x / 8] & BIT(x % 8) ? colors.text : colors.background);
    }
    GPIO(0x14) = BIT(CS);
}

void display_present(const struct mono_frame *frame)
{
    display_rows(0, SCREEN_H, frame->rows, (struct ink){0xffff, 0});
    GPIO(0x18) = BIT(CS);
    command(0x29);
    GPIO(0x14) = BIT(CS) | BIT(BL);
}
