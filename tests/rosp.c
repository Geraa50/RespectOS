#include "kernel/studio_s01.h"
#include "kernel/cardkb2_poll.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define SID "0123456789abcdef"
#define OTHER "fedcba9876543210"
#define F(fields) "\x02ROSP/1 " SID " " fields "\n"
#define O(fields) "\x02ROSP/1 " OTHER " " fields "\n"

static struct studio_s01 studio;
static struct terminal term;
static struct input_state input;
static char out[8192], code[7], lcd[ROSP_BODY_MAX + 1];
static unsigned length, shown, chunks, quota, sequence, lcd_order, shown_order;
static int lcd_ready;

static unsigned packet(const char *data, unsigned n)
{
    assert(n <= 63 && length + n < sizeof out);
    if (!quota) return 0;
    --quota;
    ++chunks;
    memcpy(out + length, data, n);
    length += n;
    out[length] = 0;
    if (strstr(out, " AI_STATUS shown\n") && !shown_order) shown_order = ++sequence;
    return n;
}

static void drain(void)
{
    quota = 32;
    while (studio.head != studio.tail || studio.terminate_frame) {
        assert(quota);
        studio_pump(&studio, packet);
    }
}

static void check(const char *text)
{
    drain();
    assert(!strcmp(out, text));
    length = 0;
    *out = 0;
}

static void text(const char *s) { studio_text(&studio, s); }
static void info(unsigned page) { assert(page == 1); text("INFO"); }

static int pair(void *ctx, const char *pin)
{
    (void)ctx;
    if (!lcd_ready) return 0;
    strcpy(code, pin ? pin : "");
    return 1;
}

static int show(void *ctx, const char *body)
{
    (void)ctx;
    if (!lcd_ready) return 0;
    strcpy(lcd, body);
    ++shown;
    lcd_order = ++sequence;
    return 1;
}

static void feed(enum studio_source source, const char *s)
{
    while (*s) {
        unsigned char c = *s++;
        if (source == STUDIO_USB) {
            if (rosp_usb(&studio.rosp, c, studio.now)) continue;
            if (c == 0x1e) { text("DIAG\n"); continue; }
        }
        studio_key(&studio, &input, source, c, 0);
    }
}

static void usb(const char *s) { feed(STUDIO_USB, s); }
static void card(const char *s) { feed(STUDIO_CARD, s); }
static void time_at(uint32_t t) { studio_tick(&studio, t); }

static void init(void)
{
    term = (struct terminal){.write = text, .info = info};
    input = (struct input_state){0};
    studio_init(&studio, &term, (struct rosp_io){.pair = pair, .show = show});
    lcd_ready = 1;
    length = shown = chunks = sequence = lcd_order = shown_order = 0;
    *out = *code = *lcd = 0;
}

static void handshake(void)
{
    usb(F("0 HELLO offer 004201")); check(F("0 HELLO ready"));
    assert(!strcmp(code, "004201"));
    card("\n"); check(F("0 HELLO confirm"));
    assert(!*code);
    usb(F("0 HELLO paired")); check(F("0 HELLO paired") F("0 HELLO mode LOCAL"));
}

static void pairing(void)
{
    init();
    card("/ai test\n"); check("ERR NOT_PAIRED\r\n> ");
    usb(F("2 AI_REQUEST hi")); check(F("2 ERROR NOT_PAIRED"));
    usb(F("0 HELLO offer 12345")); check(F("0 ERROR BAD_FRAME"));
    usb(F("0 HELLO offer 12345a")); check(F("0 ERROR BAD_FRAME"));
    lcd_ready = 0;
    usb(F("0 HELLO offer 004201")); check(F("0 ERROR BUSY"));
    lcd_ready = 1;
    usb(F("0 HELLO offer 004201")); check(F("0 HELLO ready"));
    assert(!strcmp(code, "004201"));
    usb(O("0 HELLO offer 654321")); check(O("0 ERROR BUSY"));
    usb(F("0 HELLO offer 604201")); check(F("0 ERROR ID_CONFLICT"));
    usb("\n" F("0 HELLO paired")); check("\r\n> " F("0 ERROR NOT_PAIRED"));
    time_at(59999);
    usb(F("0 HELLO offer 004201")); check(F("0 HELLO ready"));
    time_at(60000); check(F("0 ERROR TIMEOUT"));
    assert(!*code);
    usb(F("0 HELLO offer 004201")); check(F("0 ERROR STALE"));
    usb(F("0 HELLO paired") F("0 HELLO resume"));
    check(F("0 ERROR NOT_PAIRED") F("0 ERROR NOT_PAIRED"));
    init();
    handshake();
    usb(O("0 HELLO offer 444444")); check(O("0 HELLO ready"));
    usb(F("0 HELLO resume")); check(F("0 HELLO resumed") F("0 HELLO mode LOCAL"));
    card("\n"); check(O("0 HELLO confirm"));
    usb(O("0 HELLO offer 444444")); check(O("0 HELLO ready") O("0 HELLO confirm"));
    usb(O("0 HELLO paired")); check(O("0 HELLO paired") O("0 HELLO mode LOCAL"));
    usb(F("0 HELLO resume")); check(F("0 ERROR NOT_PAIRED"));
}

static void routing(void)
{
    init();
    handshake();
    card("add 6 7\nwhat\n"); check("13\r\n> Offline: server unavailable\r\n> ");
    card("/mode ai\n"); check(F("0 HELLO mode AI") "mode AI\r\n> ");
    card("/mode ai\n"); check("mode AI\r\n> ");
    card("/info\n/nothing\nadd bad\n"); check("INFO\r\n> ERR command\r\n> ERR add\r\n> ");
    usb("/ai forbidden\nplain\n"); check("ERR CARDKB2_ONLY\r\n> Offline: server unavailable\r\n> ");
    usb("/ai "); card("no\n"); check("ERR CARDKB2_ONLY\r\n> ");
    card("/ai no"); usb("\r"); check("ERR CARDKB2_ONLY\r\n> ");
    card("abc "); usb(F("0 HELLO resume")); card(" def\n");
    check(F("0 HELLO resumed") F("0 HELLO mode AI") F("1 AI_REQUEST abc  def") "AI pending\r\n> ");
    usb(F("1 AI_STATUS done S01 OK #1")); check(F("1 AI_STATUS shown"));
    assert(shown == 1 && lcd_order < shown_order && !strcmp(lcd, "S01 OK #1"));
    card("/mode local\n/ai Yo\n");
    check(F("0 HELLO mode LOCAL") "mode LOCAL\r\n> " F("3 AI_REQUEST Yo") "AI pending\r\n> ");
}

enum { CARD_CYCLES_PER_US = 240, FAILED_READ_US = 2000 };
static struct cardkb2_poll keyboard;
static uint32_t card_us;
static volatile uint32_t card_switches;
static unsigned card_reads;
static int card_raw;

static uint32_t card_cycles(void) { return card_us * CARD_CYCLES_PER_US; }

static int read_card(void)
{
    ++card_reads;
    if (card_raw < 0) card_us += FAILED_READ_US;
    return card_raw;
}

static enum cardkb2_clear_result clear_card(void)
{
    assert(0 && "No pre-START SDA failure in this test");
    return CARDKB2_CLEAR_SKIPPED;
}

static void poll_card(uint32_t elapsed_us, int raw, int expected, unsigned did_read)
{
    unsigned reads = card_reads;
    card_us += elapsed_us;
    card_raw = raw;
    time_at(card_us / 1000);
    int key = cardkb2_poll_key(&keyboard, card_cycles, read_card, &card_switches, clear_card);
    assert(key == expected && card_reads == reads + did_read);
    if (key) studio_key(&studio, &input, STUDIO_CARD, key, 0);
}

static void card_key(int raw)
{
    poll_card(10000, raw, raw, 1);
    assert(keyboard.status == CARDKB2_ACK);
}

static void check_edit_layout(const char *line, unsigned russian)
{
    assert(term.length == strlen(line) && !memcmp(term.line, line, term.length));
    assert(!term.rejected && !term.cr && !input.menu && input.russian == russian);
}

static void check_edit(const char *line) { check_edit_layout(line, 0); }

static void card_type(const char *line)
{
    check_edit("");
    for (unsigned i = 0; line[i]; ++i) {
        card_key((unsigned char)line[i]);
        assert(term.length == i + 1 && !memcmp(term.line, line, i + 1));
        check("");
    }
    check_edit(line);
}

static void pair_cardkb2(void)
{
    init();
    card_us = card_reads = 0;
    cardkb2_poll_init(&keyboard, card_cycles(), CARD_CYCLES_PER_US);
    usb(F("0 HELLO offer 004201")); check(F("0 HELLO ready"));
    card_key('a'); check(""); check_edit("");
    card_key('\n'); check(F("0 HELLO confirm")); check_edit("");
    usb(F("0 HELLO paired")); check(F("0 HELLO paired") F("0 HELLO mode LOCAL"));
}

static void cardkb2_after_pairing(int outage)
{
    pair_cardkb2();
    card_type("add 6 7");
    card_key('\n'); check("13\r\n> "); check_edit("");

    if (outage) {
        poll_card(10000, -1, 0, 1);
        assert(keyboard.status == CARDKB2_ERROR);
        /* Retry from the end of the failed read, not its start. */
        poll_card(249999, -1, 0, 0);
        poll_card(1, -1, 0, 1);
        assert(keyboard.status == CARDKB2_ERROR);
        /* The mock bus is back, but no read happens before the retry. */
        poll_card(249999, 0, 0, 0);
        assert(keyboard.status == CARDKB2_ERROR);
        poll_card(1, 0, 0, 1);
        assert(keyboard.status == CARDKB2_ACK);
        check(""); check_edit("");
    }

    card_type("add 2 8");
    card_key('\b'); check(""); check_edit("add 2 ");
    poll_card(10000, 0, 0, 1); check(""); check_edit("add 2 ");
    card_key('9'); check(""); check_edit("add 2 9");
    card_key('\n'); check("11\r\n> "); check_edit("");

    card_type("/ai test");
    card_key('\n'); check(F("1 AI_REQUEST test") "AI pending\r\n> "); check_edit("");
    usb(F("1 AI_STATUS accepted")); check("");
    usb(F("1 AI_STATUS done S01 OK #1")); check(F("1 AI_STATUS shown"));
    assert(shown == 1 && lcd_order < shown_order && !strcmp(lcd, "S01 OK #1"));
}

static void cardkb2_utf8_after_outage(void)
{
    pair_cardkb2();
    card_type("/ai ");
    input_action(&input, LAYOUT); /* StickS3 button B, not a CardKB2 byte. */
    check_edit_layout("/ai ", 1);
    card_key('G'); card_key('h'); card_key('b'); card_key('d');
    check_edit_layout("/ai Прив", 1); check("");

    poll_card(10000, -1, 0, 1);
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        assert(keyboard.status == CARDKB2_ERROR);
        check_edit_layout("/ai Прив", 1); check("");
        poll_card(249999, 0, 0, 0);
        assert(keyboard.status == CARDKB2_ERROR);
        check_edit_layout("/ai Прив", 1); check("");
        poll_card(1, attempt < 2 ? -1 : 0, 0, 1);
    }
    assert(keyboard.status == CARDKB2_ACK);
    check_edit_layout("/ai Прив", 1); check("");

    card_key('t'); card_key('n');
    check_edit_layout("/ai Привет", 1); check("");
    input_action(&input, LAYOUT);
    check_edit("/ai Привет"); check("");
    card_key('\n');
    check(F("1 AI_REQUEST Привет") "AI pending\r\n> "); check_edit("");
    poll_card(10000, 0, 0, 1); check(""); check_edit("");
}

static void jobs(void)
{
    init();
    handshake();
    usb(F("1 AI_REQUEST wrong") F("2 AI_REQUEST " "Привет"));
    check(F("1 ERROR BAD_FRAME") F("2 AI_STATUS accepted"));
    usb(F("2 AI_REQUEST Привет") F("2 AI_REQUEST other") F("4 AI_REQUEST busy"));
    check(F("2 AI_STATUS accepted") F("2 ERROR ID_CONFLICT") F("4 ERROR BUSY"));
    card("/ai busy\n"); check("ERR BUSY\r\n> ");
    lcd_ready = 0;
    usb(F("2 AI_STATUS done S01 OK #2")); check("");
    assert(!shown);
    time_at(1100); check("");
    usb(F("0 HELLO resume"));
    check(F("0 HELLO resumed") F("0 HELLO mode LOCAL") F("2 AI_STATUS accepted"));
    lcd_ready = 1;
    time_at(1200); check(F("2 AI_STATUS shown"));
    usb(F("2 AI_STATUS done S01 OK #2") F("2 AI_REQUEST Привет") F("2 AI_STATUS done changed"));
    check(F("2 AI_STATUS shown") F("2 AI_STATUS shown") F("2 ERROR ID_CONFLICT"));
    assert(shown == 1);
    usb(F("4 AI_REQUEST next") F("4 AI_STATUS done S01 OK #4") F("2 AI_REQUEST Привет"));
    check(F("4 AI_STATUS accepted") F("4 AI_STATUS shown") F("2 ERROR STALE"));
    card("/ai one\n"); check(F("1 AI_REQUEST one") "AI pending\r\n> ");
    usb(F("1 AI_STATUS accepted")); check("");
    time_at(3200); check(F("1 AI_REQUEST one"));
    usb(F("0 HELLO resume")); check(F("0 HELLO resumed") F("0 HELLO mode LOCAL") F("1 AI_REQUEST one"));
    usb(F("0 HELLO resume")); check(F("0 HELLO resumed") F("0 HELLO mode LOCAL"));
    time_at(5200); check(F("1 ERROR TIMEOUT"));
    usb(F("1 AI_STATUS done late")); check(F("1 ERROR STALE"));
    card("/ai manual\n"); check(F("3 AI_REQUEST manual") "AI pending\r\n> ");
    usb(O("3 ERROR BUSY") F("3 AI_STATUS done ok")); check(F("3 AI_STATUS shown"));
    assert(shown == 3);
    studio.rosp.next_odd = UINT32_MAX;
    card("/ai final\n"); check(F("4294967295 AI_REQUEST final") "AI pending\r\n> ");
    usb(F("4294967295 ERROR BAD_FRAME")); check("");
    card("/ai overflow\n"); check("ERR STALE\r\n> ");
}

static void stream(void)
{
    init();
    time_at(UINT32_MAX - 100);
    usb("\x1e\x02garbage\x1e"); check("DIAG\n");
    time_at(399);
    usb("/info\x1e\n/info\n"); check("INFO\r\n> ");
    usb("\x02ROSP/1 a\n\x02ROSP/2 " SID " 0 HELLO resume\n"); check(F("0 ERROR BAD_VERSION"));
    usb("\x02ROSP/2 " SID " 0 ERROR BAD_FRAME\n" F("4294967296 AI_REQUEST x")); check("");
    usb("\x02junk" F("0 HELLO offer 004201")); check(F("0 HELLO ready"));
    card("\n"); check(F("0 HELLO confirm"));
    usb(F("0 HELLO paired")); check(F("0 HELLO paired") F("0 HELLO mode LOCAL"));
    usb(F("2 AI_REQUEST \xc0\xbf") F("2 AI_REQUEST \xc2\x80") F("2 AI_REQUEST hi\x1e"));
    check(F("2 ERROR BAD_FRAME") F("2 ERROR BAD_FRAME") F("2 ERROR BAD_FRAME"));
    char body[122], frame[300];
    memset(body, 'a', 119);
    strcpy(body + 119, "é");
    snprintf(frame, sizeof frame, "\x02ROSP/1 " SID " 2 AI_REQUEST %s\n", body);
    usb(frame); check(F("2 ERROR BAD_FRAME"));
    strcpy(body + 118, "é");
    snprintf(frame, sizeof frame, "\x02ROSP/1 " SID " 2 AI_REQUEST %s\n", body);
    frame[63] = 0;
    usb(frame); check("");
    frame[63] = 'a';
    usb(frame + 63); check(F("2 AI_STATUS accepted"));
    usb(F("2 AI_STATUS done yes")); check(F("2 AI_STATUS shown"));
    /* A parseable but unknown type can bring a frame to the wire limit. */
    strcpy(frame, "\x02ROSP/1 " SID " 4 ");
    memset(frame + strlen(frame), 'X', ROSP_FRAME_MAX - strlen(frame) - 1);
    strcpy(frame + 191, "\n");
    assert(strlen(frame) == ROSP_FRAME_MAX);
    usb(frame); check(F("4 ERROR BAD_FRAME"));
    strcpy(frame + 191, "X\n");
    usb(frame); check("");
    const char with_nul[] = F("4 AI_REQUEST x\0y");
    for (unsigned i = 0; i < sizeof with_nul - 1; ++i)
        assert(rosp_usb(&studio.rosp, (uint8_t)with_nul[i], studio.now));
    check(F("4 ERROR BAD_FRAME"));
    usb("\x1e"); check("DIAG\n");
    char line[128];
    strcpy(line, "/ai "); memset(line + 4, 'x', 120); strcpy(line + 124, "\n");
    card(line);
    quota = 1;
    studio_pump(&studio, packet);
    assert(length == 63);
    text("before\x02" "after\n");
    drain();
    assert(strstr(out, "\nAI pending\r\n> beforeafter\n"));
    assert(!strchr(out + 1, ROSP_STX) && chunks >= 3);
    *out = 0; length = 0;
    time_at(2399);
    quota = 1;
    studio_pump(&studio, packet);
    assert(length == 63);
    time_at(2899);
    text("terminal\n");
    drain();
    assert(!strcmp(out + 63, "\x02\nterminal\n"));
}

static void recovery_reply_packets(void)
{
    const struct cardkb2_poll poll = {
        .status = CARDKB2_ERROR,
        .first_error = CARDKB2_ERR_RELEASE, .last_error = CARDKB2_ERR_RELEASE,
        .first_tick = 1, .attempts = UINT32_MAX, .verified = UINT32_MAX,
    };
    init();
    assert(cardkb2_poll_probe(&poll, 0x1e, text));
    check("CardKB2: 0x5F error release release 1 clear 4294967295 4294967295\r\n");
    assert(chunks == 2);
}

int main(void)
{
    pairing(); routing(); cardkb2_after_pairing(0); cardkb2_after_pairing(1);
    cardkb2_utf8_after_outage(); jobs(); stream(); recovery_reply_packets();
    puts("ROSP/1 device tests passed");
}
