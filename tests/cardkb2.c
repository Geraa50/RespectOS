#include <assert.h>
#include <limits.h>
#include <string.h>
#include "shell/input.h"

static char output[128];
static unsigned info_calls, info_page;

static void write_text(const char *text)
{
    assert(strlen(output) + strlen(text) < sizeof output);
    strcat(output, text);
}

static void show_info(unsigned page)
{
    ++info_calls;
    info_page = page;
}

static void card_byte(struct input_state *state, struct terminal *term, int raw)
{
    int byte = cardkb2_key(raw);
    if (byte) input_byte(state, term, byte);
}

static void card_text(struct input_state *state, struct terminal *term, const char *text)
{
    while (*text) card_byte(state, term, (uint8_t)*text++);
}

static void button(struct input_state *state, enum action tap, int ticks)
{
    struct key_state key = {0};
    for (int i = 0; i < ticks + 3; ++i)
        input_action(state, key_tick(&key, i < ticks, tap));
}

static void expect_line(const struct terminal *term, const char *line)
{
    assert(term->length == strlen(line));
    assert(!memcmp(term->line, line, term->length));
    assert(!term->rejected);
}

int main(void)
{
    assert(cardkb2_key(INT_MIN) == 0);
    assert(cardkb2_key(-1) == 0);
    assert(cardkb2_key(INT_MAX) == 0);
    assert(cardkb2_key(0x10a) == 0); /* Must not narrow to LF. */
    assert(cardkb2_key(0x08) == '\b');
    assert(cardkb2_key(0x0a) == '\n');
    assert(cardkb2_key(0x1b) == 27);
    assert(cardkb2_key(0x2f) == '/');
    assert(cardkb2_key(0x2b) == '+');
    for (int raw = 0; raw <= 0xff; ++raw)
        if (raw != 0x08 && raw != 0x0a && raw != 0x1b)
            assert(cardkb2_key(raw) == (raw >= ' ' && raw <= '~' ? raw : 0));

    struct input_state state = {0};
    struct terminal term = {.write = write_text, .info = show_info};
    assert(!state.menu && !state.russian);
    card_text(&state, &term, "/info\n");
    assert(info_calls == 1 && info_page == 1);
    card_text(&state, &term, "/info +2\n");
    assert(info_calls == 2 && info_page == 2);
    assert(!strcmp(output, "\r\n> \r\n> "));
    output[0] = 0;

    card_text(&state, &term, "echo x\b");
    expect_line(&term, "echo ");
    button(&state, LAYOUT, 12);
    assert(state.russian);
    card_text(&state, &term, "Ghbdtnz");
    expect_line(&term, "echo Приветя");
    card_byte(&state, &term, 0x08);
    expect_line(&term, "echo Привет");

    button(&state, MENU, 12);
    assert(state.menu);
    card_text(&state, &term, "ignored\b\n");
    assert(!output[0]);
    card_byte(&state, &term, 0x1b);
    assert(!state.menu && state.russian);
    expect_line(&term, "echo Привет");
    button(&state, MENU, 12);
    assert(state.menu);
    button(&state, MENU, 100);
    assert(!state.menu && state.russian);
    expect_line(&term, "echo Привет");

    /* Simulate no CardKB2: USB bytes bypass the CardKB2 filter. */
    for (const char *p = " Ёж\177\r\n"; *p; ++p) {
        card_byte(&state, &term, -1);
        card_byte(&state, &term, 0);
        input_byte(&state, &term, (uint8_t)*p);
    }
    assert(!strcmp(output, "Привет Ё\r\n> "));
    expect_line(&term, "");
    button(&state, LAYOUT, 12);
    assert(!state.russian);
}
