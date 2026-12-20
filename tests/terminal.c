#include <assert.h>
#include <string.h>
#include "shell/terminal.h"

static char output[256];
static void write_text(const char *text)
{
    assert(strlen(output) + strlen(text) < sizeof output);
    strcat(output, text);
}

static void info(void) { write_text("info"); }
static struct terminal t = {.write = write_text, .info = info};

static void check(const char *line, const char *want)
{
    output[0] = 0;
    while (*line) terminal_feed(&t, *line++);
    terminal_feed(&t, '\r');
    terminal_feed(&t, '\n');
    assert(!strncmp(output, want, strlen(want)));
    assert(!strcmp(output + strlen(want), "\r\n> "));
}

int main(void)
{
    check("/info", "info");
    check("echo Привет!я\b", "Привет!");
    check("/echo А🙂\177 Б", "А Б");
    check("echo \xed\xa0\x80", "ERR input");
    check("echo \xe0", "ERR input");
    check("/add 6 7", "13");
    check("add -2147483648 +0", "-2147483648");
    check("add 2147483647 1", "ERR add");
    check("add -2147483648 -1", "ERR add");
    check("add 1-2", "ERR add");
    check("add 1 2 3", "ERR add");
    check("/addition 1 2", "ERR command");
    for (int i = 0; i < 128; ++i) terminal_feed(&t, ' ');
    check("/info", "ERR input");
    check("add 0 0", "0");
}
