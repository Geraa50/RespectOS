#include <assert.h>
#include <stdint.h>
#include <string.h>
#ifdef RESPECT_STUDIO_S01
#include <stdio.h>
#endif

static volatile uint32_t *reg(uint32_t addr);
static uint32_t cycles(void);
#define REG(addr) (*reg(addr))
#define CARDKB2_CYCLES() cycles()
#include "drivers/sticks3/cardkb2.c"
#include "kernel/cardkb2_poll.h"

enum { GPIO_BASE = 0x60004000u, ENABLE = 0x24, RELEASE = 0x28, IN = 0x3c,
       IDLE = 1, ACK_BIT = 10, FIRST_DATA = 11, NACK_BIT = 19, STOP = 20 };
static volatile uint32_t written, inputs;
static unsigned pending, phase, timed_out_phase, low_sda_phase, address_nack, data;
static uint32_t now;

#ifdef RESPECT_STUDIO_S01
static struct {
    unsigned active, idle_scl_low, release_after, lose_sda_on_stop;
    unsigned rises, stops;
    uint32_t driven, low_at, rise_at, stretch[11];
} clear_fake;

static uint32_t clear_levels(void)
{
    uint32_t levels = 0;
    if (!clear_fake.idle_scl_low &&
        now - clear_fake.rise_at >= clear_fake.stretch[clear_fake.rises]) levels |= BIT(SCL);
    if (clear_fake.rises >= clear_fake.release_after &&
        !(clear_fake.lose_sda_on_stop && clear_fake.stops)) levels |= BIT(SDA);
    return levels & ~clear_fake.driven;
}

static void clear_commit(void)
{
    if (pending == ENABLE) {
        if (written & BIT(SDA)) {
            assert(clear_fake.driven & BIT(SCL));
            assert(clear_fake.rises == clear_fake.release_after);
            assert(clear_fake.stops == 0);
        }
        if (written & BIT(SCL)) clear_fake.low_at = now;
        clear_fake.driven |= written;
    } else if (pending == RELEASE) {
        if ((written & BIT(SCL)) && (clear_fake.driven & BIT(SCL))) {
            assert(now - clear_fake.low_at >= 5 || written == (BIT(SDA) | BIT(SCL)));
            assert(++clear_fake.rises < sizeof clear_fake.stretch / sizeof clear_fake.stretch[0]);
            clear_fake.rise_at = now;
        }
        if (written == BIT(SDA) && (clear_fake.driven & BIT(SDA))) {
            assert(clear_levels() & BIT(SCL));
            assert(now - clear_fake.rise_at >= clear_fake.stretch[clear_fake.rises] + 5);
            ++clear_fake.stops;
        }
        clear_fake.driven &= ~written;
    }
    pending = 0;
}
#endif

static volatile uint32_t *reg(uint32_t addr)
{
#ifdef RESPECT_STUDIO_S01
    if (clear_fake.active) {
        clear_commit();
        pending = addr - GPIO_BASE;
        assert(pending == ENABLE || pending == RELEASE || pending == IN);
        if (pending != IN) return &written;
        inputs = clear_levels();
        return &inputs;
    }
#endif
    /* A register write is visible at the next access. */
    if (pending == RELEASE && (written & BIT(SCL))) ++phase;
    pending = addr - GPIO_BASE;
    if (pending != IN) return &written;

    inputs = phase == timed_out_phase ? 0 : BIT(SCL);
    if (phase != low_sda_phase &&
        (phase == ACK_BIT ? address_nack :
         phase >= FIRST_DATA && phase < NACK_BIT ? data & (1u << (NACK_BIT - 1 - phase)) : 1))
        inputs |= BIT(SDA);
    return &inputs;
}

static uint32_t cycles(void)
{
#ifdef RESPECT_STUDIO_S01
    if (clear_fake.active) clear_commit();
#endif
    return now++;
}

static void bus(unsigned mhz, unsigned timeout, unsigned low_sda, unsigned nack)
{
    cardkb2_init(mhz);
    pending = phase = 0;
    timed_out_phase = timeout;
    low_sda_phase = low_sda;
    address_nack = nack;
    data = 0xa5;
}

static void causes(void)
{
    bus(0, 0, 0, 0);
    assert(cardkb2_read() == READ_ERROR(INIT) && phase == 0);
    bus(1001, 0, 0, 0);
    assert(cardkb2_read() == READ_ERROR(INIT) && phase == 0);
    /* Every SCL raise, including address ACK, master NACK, and STOP. */
    for (unsigned i = IDLE; i <= STOP; ++i) {
        bus(1, i, 0, 0);
        assert(cardkb2_read() == READ_ERROR(SCL));
    }
    bus(1, 0, IDLE, 0);
    assert(cardkb2_read() == READ_ERROR(SDA));
    bus(1, 0, 0, 1);
    assert(cardkb2_read() == READ_ERROR(NACK));
    bus(1, ACK_BIT + 1, 0, 1);
    assert(cardkb2_read() == READ_ERROR(NACK)); /* Failed cleanup preserves cause. */
    bus(1, 0, NACK_BIT, 0);
    assert(cardkb2_read() == READ_ERROR(RELEASE));
    bus(1, 0, STOP, 0);
    assert(cardkb2_read() == READ_ERROR(STOP));
    bus(1, STOP, STOP, 0);
    assert(cardkb2_read() == READ_ERROR(SCL));
    bus(1, 0, 0, 0);
    assert(cardkb2_read() == 0xa5);
    bus(1, 0, 0, 0);
    data = 0;
    assert(cardkb2_read() == 0);
}

#ifdef RESPECT_STUDIO_S01
static struct cardkb2_poll poll;
static volatile uint32_t switches;
static unsigned reads, tick, writes;
static char output[128];
static unsigned clear_calls;

static void setup_clear(unsigned release_after)
{
    memset(&clear_fake, 0, sizeof clear_fake);
    clear_fake.release_after = release_after;
}

static enum cardkb2_clear_result clear_bus(void)
{
    ++clear_calls;
    pending = 0;
    clear_fake.active = 1;
    enum cardkb2_clear_result result = cardkb2_bus_clear();
    clear_commit();
    assert(!clear_fake.driven);
    clear_fake.active = 0;
    return result;
}

static int read_card(void)
{
    ++reads;
    int byte = cardkb2_read();
    switches += tick;
    return byte;
}

static void write_text(const char *text)
{
    ++writes;
    assert(strlen(text) < sizeof output);
    strcpy(output, text);
}

static void probe(const char *expected)
{
    writes = 0;
    assert(!cardkb2_poll_probe(&poll, 0x1d, write_text));
    assert(!writes);
    assert(cardkb2_poll_probe(&poll, 0x1e, write_text));
    assert(writes == 1 && !strcmp(output, expected));
}

static void step(uint32_t elapsed, unsigned did_read, int key)
{
    unsigned before = reads;
    now = poll.last_poll + elapsed;
    assert(cardkb2_poll_key(&poll, cycles, read_card, &switches, clear_bus) == key);
    assert(reads == before + did_read);
}

static void wire(void)
{
    static const struct {
        unsigned mhz, timeout, low_sda, nack;
        const char *reply;
    } cases[] = {
        {0, 0, 0, 0, "CardKB2: 0x5F error init init 0\r\n"},
        {1, IDLE, 0, 0, "CardKB2: 0x5F error scl scl 0\r\n"},
        {1, 0, IDLE, 0, "CardKB2: 0x5F error sda sda 0\r\n"},
        {1, 0, 0, 1, "CardKB2: 0x5F error nack nack 0\r\n"},
        {1, 0, NACK_BIT, 0, "CardKB2: 0x5F error release release 0\r\n"},
        {1, 0, STOP, 0, "CardKB2: 0x5F error stop stop 0\r\n"},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        cardkb2_poll_init(&poll, now, 1);
        bus(cases[i].mhz, cases[i].timeout, cases[i].low_sda, cases[i].nack);
        step(CARDKB2_POLL_US, 1, 0);
        probe(cases[i].reply);
    }
}

static void series(void)
{
    cardkb2_poll_init(&poll, now, 1);
    probe("CardKB2: 0x5F not polled\r\n");
    bus(1, 0, 0, 1);
    switches = UINT32_MAX;
    tick = 1;
    step(CARDKB2_POLL_US - 1, 0, 0);
    step(CARDKB2_POLL_US, 1, 0);
    assert(switches == 0);
    probe("CardKB2: 0x5F error nack nack 1\r\n");

    bus(1, 0, NACK_BIT, 0);
    tick = 0;
    step(CARDKB2_RETRY_US - 1, 0, 0);
    probe("CardKB2: 0x5F error nack nack 1\r\n");
    step(CARDKB2_RETRY_US, 1, 0);
    probe("CardKB2: 0x5F error nack release 1\r\n");

    bus(1, 0, 0, 0);
    data = 0;
    step(CARDKB2_RETRY_US, 1, 0);
    probe("CardKB2: 0x5F ACK\r\n");
    bus(1, STOP, 0, 0);
    step(CARDKB2_POLL_US, 1, 0);
    probe("CardKB2: 0x5F error scl scl 0\r\n");

    bus(1, 0, STOP, 0);
    tick = 1;
    step(CARDKB2_RETRY_US, 1, 0);
    probe("CardKB2: 0x5F error scl stop 0\r\n");

    bus(1, 0, 0, 0);
    data = 'k';
    step(CARDKB2_RETRY_US, 1, 'k');
    probe("CardKB2: 0x5F ACK\r\n");
    bus(1, 0, IDLE, 0);
    step(CARDKB2_POLL_US, 1, 0);
    probe("CardKB2: 0x5F error sda sda 1\r\n");
}

static void clear_gpio(void)
{
    bus(1, 0, 0, 0);
    setup_clear(0); /* SDA already free. */
    assert(clear_bus() == CARDKB2_CLEAR_SKIPPED && !clear_fake.rises && !clear_fake.stops);
    setup_clear(1);
    clear_fake.idle_scl_low = 1;
    assert(clear_bus() == CARDKB2_CLEAR_SKIPPED && !clear_fake.rises && !clear_fake.stops);
    for (unsigned pulses = 1; pulses <= 9; ++pulses) {
        setup_clear(pulses);
        assert(clear_bus() == CARDKB2_CLEAR_DONE);
        assert(clear_fake.rises == pulses + 1 && clear_fake.stops == 1);
    }
    setup_clear(10); /* Held for all nine pulses: no STOP can be formed. */
    assert(clear_bus() == CARDKB2_CLEAR_FAILED && clear_fake.rises == 9 && !clear_fake.stops);

    setup_clear(3);
    clear_fake.stretch[1] = 700;
    clear_fake.stretch[2] = 700;
    now = UINT32_MAX - 100;
    uint32_t start = now;
    assert(clear_bus() == CARDKB2_CLEAR_FAILED && clear_fake.rises == 2 && !clear_fake.stops);
    assert(now - start >= 1000 && now - start <= 1001); /* One deadline across pulses, wraps. */

    setup_clear(1);
    clear_fake.stretch[2] = 1000; /* STOP cannot raise SCL. */
    assert(clear_bus() == CARDKB2_CLEAR_FAILED && clear_fake.rises == 2 && !clear_fake.stops);
    setup_clear(1);
    clear_fake.lose_sda_on_stop = 1;
    assert(clear_bus() == CARDKB2_CLEAR_FAILED && clear_fake.rises == 2 && clear_fake.stops == 1);
}

static void recovery(void)
{
    cardkb2_poll_init(&poll, now, 1);
    clear_calls = tick = 0;
    setup_clear(3);
    bus(1, 0, NACK_BIT, 0);
    step(CARDKB2_POLL_US, 1, 0);
    probe("CardKB2: 0x5F error release release 0\r\n");
    bus(1, 0, IDLE, 0);
    step(CARDKB2_RECOVERY_US - 1, 0, 0);
    assert(!clear_calls);
    step(CARDKB2_RECOVERY_US, 1, 0);
    assert(clear_calls == 1 && clear_fake.rises == 4 && clear_fake.stops == 1);
    probe("CardKB2: 0x5F error release sda 0 clear 1 0\r\n");
    bus(1, 0, 0, 0);
    data = 'k';
    step(CARDKB2_RECOVERY_US - 1, 0, 0);
    step(CARDKB2_RECOVERY_US, 1, 'k');
    probe("CardKB2: 0x5F ACK clear 1 1\r\n");

    /* SDA -> SDA qualifies too, but the next failed read cancels verification. */
    setup_clear(1);
    bus(1, 0, IDLE, 0);
    step(CARDKB2_POLL_US, 1, 0);
    assert(clear_calls == 1);
    bus(1, IDLE, 0, 0);
    step(CARDKB2_RECOVERY_US, 1, 0);
    assert(clear_calls == 1);
    bus(1, 0, IDLE, 0);
    step(CARDKB2_RETRY_US, 1, 0);
    assert(clear_calls == 2);
    probe("CardKB2: 0x5F error sda sda 0 clear 2 1\r\n");
    bus(1, 0, IDLE, 0);
    step(CARDKB2_RECOVERY_US, 1, 0);
    assert(clear_calls == 2);
    bus(1, 0, 0, 0);
    data = 0;
    step(CARDKB2_RETRY_US - 1, 0, 0);
    step(CARDKB2_RETRY_US, 1, 0);
    probe("CardKB2: 0x5F ACK clear 2 1\r\n");

    /* A failed clear is counted but cannot be verified even by the very next read. */
    setup_clear(10);
    bus(1, 0, IDLE, 0);
    step(CARDKB2_POLL_US, 1, 0);
    bus(1, 0, IDLE, 0);
    step(CARDKB2_RECOVERY_US, 1, 0);
    assert(clear_calls == 3 && clear_fake.rises == 9);
    bus(1, 0, 0, 0);
    data = 0;
    step(CARDKB2_RETRY_US - 1, 0, 0);
    step(CARDKB2_RETRY_US, 1, 0);
    probe("CardKB2: 0x5F ACK clear 3 1\r\n");

    /* A skipped clear starts no attempt; a later successful clear can verify an empty read. */
    bus(1, 0, IDLE, 0);
    step(CARDKB2_POLL_US, 1, 0);
    setup_clear(0);
    bus(1, 0, IDLE, 0);
    step(CARDKB2_RECOVERY_US, 1, 0);
    assert(clear_calls == 4 && !clear_fake.rises);
    probe("CardKB2: 0x5F error sda sda 0 clear 3 1\r\n");
    setup_clear(1);
    bus(1, 0, IDLE, 0);
    step(CARDKB2_RETRY_US - 1, 0, 0);
    step(CARDKB2_RETRY_US, 1, 0);
    assert(clear_calls == 5);
    bus(1, 0, 0, 0);
    data = 0;
    step(CARDKB2_RECOVERY_US, 1, 0);
    probe("CardKB2: 0x5F ACK clear 4 2\r\n");

    poll.attempts = poll.verified = UINT32_MAX;
    setup_clear(1);
    bus(1, 0, IDLE, 0);
    step(CARDKB2_POLL_US, 1, 0);
    bus(1, 0, IDLE, 0);
    step(CARDKB2_RECOVERY_US, 1, 0);
    assert(clear_calls == 6);
    bus(1, 0, 0, 0);
    data = 0;
    step(CARDKB2_RECOVERY_US, 1, 0);
    probe("CardKB2: 0x5F ACK clear 4294967295 4294967295\r\n");
    bus(1, 0, NACK_BIT, 0);
    tick = 1;
    step(CARDKB2_POLL_US, 1, 0);
    probe("CardKB2: 0x5F error release release 1 clear 4294967295 4294967295\r\n");
}

static void repeated_release(void)
{
    cardkb2_poll_init(&poll, now, 1);
    clear_calls = tick = 0;
    const uint32_t waits[] = {CARDKB2_POLL_US, CARDKB2_RECOVERY_US,
                              CARDKB2_RETRY_US, CARDKB2_RETRY_US};
    for (unsigned i = 0; i < sizeof waits / sizeof waits[0]; ++i) {
        bus(1, 0, NACK_BIT, 0);
        step(waits[i] - 1, 0, 0);
        step(waits[i], 1, 0);
        probe("CardKB2: 0x5F error release release 0\r\n");
    }
    assert(!clear_calls);
}

static uint32_t step_due(int key)
{
    uint32_t wait = poll.interval;
    step(wait - 1, 0, 0);
    step(wait, 1, key);
    return wait;
}

/* Compare the same fake GPIO trace before and after a polling policy change. */
static void timing(void)
{
    now = UINT32_MAX - 11000; /* Exercise wrap even with the short retry. */
    cardkb2_poll_init(&poll, now, 1);
    clear_calls = tick = 0;
    for (unsigned persistent = 0; persistent <= 1; ++persistent) {
        setup_clear(3);
        bus(1, 0, NACK_BIT, 0);
        step_due(0);
        uint32_t release_end = poll.last_poll;
        bus(1, 0, IDLE, 0);
        unsigned retry = step_due(0);
        assert(clear_calls == persistent + 1 && poll.clear == CARDKB2_CLEAR_DONE);
        bus(1, 0, persistent ? IDLE : 0, 0);
        data = 'k';
        unsigned verify = step_due(persistent ? 0 : 'k');
        if (persistent) {
            assert(poll.clear == CARDKB2_CLEAR_FAILED && poll.verified == 1);
            unsigned backoff[3];
            for (unsigned i = 0; i < 3; ++i) {
                bus(1, 0, IDLE, 0);
                backoff[i] = step_due(0);
            }
            assert(clear_calls == 2 && poll.verified == 1);
            printf("persistent SDA: retry=%u verify=%u backoff=%u/%u/%u us\n",
                   retry, verify, backoff[0], backoff[1], backoff[2]);
        } else {
            assert(poll.verified == 1);
            unsigned key_ready = now - release_end;
            bus(1, 0, 0, 0);
            data = 0;
            unsigned idle = step_due(0);
            bus(1, 0, 0, 0);
            data = 'z';
            unsigned next_key = step_due('z');
            printf("recovery: retry=%u verify=%u key-ready=%u us; normal: idle=%u key=%u us\n",
                   retry, verify, key_ready, idle, next_key);
        }
    }
}
#endif

int main(int argc, char **argv)
{
#ifdef RESPECT_STUDIO_S01
    if (argc == 2 && !strcmp(argv[1], "--timing")) {
        timing();
        return 0;
    }
#else
    (void)argc;
    (void)argv;
#endif
    causes();
#ifdef RESPECT_STUDIO_S01
    wire();
    series();
    clear_gpio();
    recovery();
    repeated_release();
#endif
}
