#include <assert.h>
#include <string.h>
#include "kernel/cardkb2_poll.h"

enum { CYCLES_PER_US = 240, MS = 1000 * CYCLES_PER_US };

static struct cardkb2_poll poll;
static uint32_t now, read_cycles;
static int raw, usb_byte;
static unsigned card_reads, usb_reads;
static char output[128];

static uint32_t cycles(void)
{
    return now;
}

static int read_card(void)
{
    ++card_reads;
    now += read_cycles;
    return raw;
}

static int read_usb(void)
{
    ++usb_reads;
    int byte = usb_byte;
    usb_byte = -1;
    return byte;
}

static void write_text(const char *text)
{
    assert(strlen(output) + strlen(text) < sizeof output);
    strcat(output, text);
}

static void start(uint32_t initial)
{
    now = initial;
    read_cycles = card_reads = usb_reads = 0;
    raw = 0;
    usb_byte = -1;
    output[0] = 0;
    cardkb2_poll_init(&poll, now, CYCLES_PER_US);
}

static int step(void)
{
    return cardkb2_poll_input(&poll, cycles, read_card, read_usb, write_text);
}

static void expect_status(const char *reply)
{
    assert(!output[0]);
    usb_byte = 0x1e;
    assert(step() == -1);
    assert(!strcmp(output, reply));
    output[0] = 0;
}

static void timing_and_status(void)
{
    start(17);
    expect_status("CardKB2: 0x5F not polled\r\n");
    now += 10 * MS - 1;
    assert(step() == -1 && card_reads == 0);

    raw = -1;
    read_cycles = 2 * MS;
    ++now;
    assert(step() == -1 && card_reads == 1 && !output[0]);
    expect_status("CardKB2: 0x5F error\r\n");
    now += 250 * MS - 1;
    assert(step() == -1 && card_reads == 1);
    ++now;
    assert(step() == -1 && card_reads == 2 && !output[0]);

    raw = 0;
    now += 250 * MS - 1;
    assert(step() == -1 && card_reads == 2);
    ++now;
    assert(step() == -1 && card_reads == 3 && !output[0]);
    expect_status("CardKB2: 0x5F ACK\r\n");

    /* Successful polls are timed from the start of the read. */
    read_cycles = 0;
    now += 8 * MS - 1;
    raw = 'a';
    assert(step() == -1 && card_reads == 3);
    ++now;
    assert(step() == 'a' && card_reads == 4 && !output[0]);

    int junk[] = {0x1e, 0x07, 0x80, 0xff, 0x10a};
    for (unsigned i = 0; i < sizeof junk / sizeof junk[0]; ++i) {
        raw = junk[i];
        now += 10 * MS;
        assert(step() == -1 && card_reads == 5 + i && !output[0]);
    }
    expect_status("CardKB2: 0x5F ACK\r\n");
}

static void wraparound(void)
{
    start(UINT32_MAX - 5 * MS);
    now += 10 * MS - 1;
    assert(step() == -1 && card_reads == 0);
    ++now;
    raw = '\n';
    assert(step() == '\n' && card_reads == 1);

    start(UINT32_MAX - 20 * MS);
    now += 10 * MS;
    raw = -1;
    read_cycles = 2 * MS;
    assert(step() == -1 && card_reads == 1 && !output[0]);
    now += 250 * MS - 1;
    assert(step() == -1 && card_reads == 1);
    ++now;
    raw = '\b';
    assert(step() == '\b' && card_reads == 2 && !output[0]);
}

static void usb_during_card_stream(void)
{
    start(0);
    raw = 'k';
    /* CardKB2 is due on every turn, even when USB has data. */
    for (int i = 0; i < 16; ++i) {
        usb_byte = 'A' + i;
        now += 10 * MS;
        assert(step() == 'k' && usb_byte == 'A' + i);
        now += 10 * MS;
        assert(step() == 'A' + i && usb_byte == -1);
    }
    assert(card_reads == 16 && usb_reads == 16);
    now += 10 * MS;
    assert(step() == 'k');
    now += 10 * MS;
    expect_status("CardKB2: 0x5F ACK\r\n");
}

static void usb_without_card(void)
{
    static const char command[] = "echo Привет\r\n";
    struct input_state input = {0};
    struct terminal term = {.write = write_text};
    start(0);
    raw = -1;
    now += 10 * MS;
    for (unsigned i = 0; command[i]; ++i) {
        usb_byte = (uint8_t)command[i];
        int byte = step();
        assert(byte == (uint8_t)command[i]);
        input_byte(&input, &term, byte);
        now += MS;
    }
    assert(card_reads == 1 && usb_reads == sizeof command - 1);
    assert(!strcmp(output, "Привет\r\n> "));
    assert(!term.length && !term.rejected);
}

static void usb_source(void)
{
    start(0);
    raw = '/';
    usb_byte = 0x1d;
    now = 10 * MS;
    int usb;
    assert(cardkb2_poll_input_source(&poll, cycles, read_card, read_usb, write_text, &usb) == '/');
    assert(!usb && usb_byte == 0x1d);
    assert(cardkb2_poll_input_source(&poll, cycles, read_card, read_usb, write_text, &usb) == 0x1d);
    assert(usb && !output[0]);
}

int main(void)
{
    timing_and_status();
    wraparound();
    usb_during_card_stream();
    usb_without_card();
    usb_source();
}
