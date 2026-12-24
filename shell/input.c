#include "input.h"

enum { FILTER = 3, HOLD = 70 };

enum action key_tick(struct key_state *key, int pressed, enum action tap)
{
    if (!!pressed != key->stable) {
        if (++key->debounce < FILTER) return NONE;
        key->stable = !!pressed;
        key->debounce = 0;
        if (!pressed) return key->held < HOLD ? tap : NONE;
        key->held = 0;
    } else key->debounce = 0;
    if (key->stable && key->held < HOLD && ++key->held == HOLD && tap == MENU)
        return BACK;
    return NONE;
}

void input_action(struct input_state *state, enum action action)
{
    if (action == MENU) state->menu ^= 1;
    if (action == BACK) state->menu = 0;
    if (action == LAYOUT) state->russian ^= 1;
}

int cardkb2_key(int raw)
{
    /* M5Stack CardKB2 I2C keymaps: printable ASCII, LF, BS, and Fn+1 (ESC). */
    if ((raw >= 0x20 && raw <= 0x7e) || raw == '\n' || raw == '\b' || raw == 0x1b)
        return raw;
    return 0;
}

static unsigned russian(uint8_t c)
{
    static const char keys[] = "`qwertyuiop[]asdfghjkl;'zxcvbnm,.~QWERTYUIOP{}ASDFGHJKL:\"ZXCVBNM<>";
    static const uint8_t letters[] = "ёйцукенгшщзхъфывапролджэячсмитьбюЁЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ";
    _Static_assert(sizeof letters == 2 * (sizeof keys - 1) + 1, "layout size");
    for (unsigned i = 0; keys[i]; ++i)
        if (keys[i] == c) return (letters[2*i] << 8) | letters[2*i+1];
    return c;
}

void input_byte(struct input_state *state, struct terminal *term, uint8_t c)
{
    if (c == 7) input_action(state, MENU);
    else if (c == 27) input_action(state, BACK);
    else if (c == 11) input_action(state, LAYOUT);
    else if (!state->menu) {
        unsigned value = state->russian && c < 128 ? russian(c) : c;
        if (value > 255) terminal_feed(term, value >> 8);
        terminal_feed(term, value & 255);
    }
}
