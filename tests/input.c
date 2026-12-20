#include <assert.h>
#include <string.h>
#include "shell/input.h"

static void press(enum action tap, int ticks, enum action expected)
{
    struct key_state key = {0};
    unsigned events = 0;
    for (int i = 0; i < ticks + 10; ++i) {
        enum action event = key_tick(&key, i < ticks, tap);
        if (event != NONE) {
            assert(event == expected);
            ++events;
        }
    }
    assert(events == (expected != NONE));
}

int main(void)
{
    press(MENU, 2, NONE);
    press(MENU, 15, MENU);
    press(MENU, 500, BACK);
    press(LAYOUT, 12, LAYOUT);
    press(LAYOUT, 500, NONE);
    struct terminal term = {0};
    struct input_state s = {0};
    const char *seq = "echo \aignored\033\vGhbdtnz\b ~`\v!";
    while (*seq) input_byte(&s, &term, *seq++);
    assert(!s.russian && !s.menu);
    assert(!strcmp(term.line, "echo Привет Ёё!"));
}
