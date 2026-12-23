#include <assert.h>
#include <string.h>
#include "shell/terminal.h"
#include "runtime/package.h"

static char output[256];
static void write_text(const char *text)
{
    assert(strlen(output) + strlen(text) < sizeof output);
    strcat(output, text);
}

static void info(unsigned page) { write_text(page == 1 ? "info" : page == 2 ? "tasks" : "heap"); }
static unsigned current = 15;
static void shutdown(int reboot) { write_text(reboot ? "reset" : "stop"); }
static void color(unsigned index) { current = index; }
static char seen_package_command[16];
static char package_arguments[16];
static struct installed_app active[SLOT_COUNT] = {
    [CALC_SLOT] = {.bytes = 1, .revision = 2},
    [SNAKE_SLOT] = {.bytes = 1, .revision = 3},
};
const struct installed_app *package_info(enum slot slot) { return &active[slot]; }
static void package(const char *command, const char *arguments)
{
    assert(strlen(command) < sizeof seen_package_command && strlen(arguments) < sizeof package_arguments);
    strcpy(seen_package_command, command);
    strcpy(package_arguments, arguments);
    if (strcmp(command, "rollback") || strcmp(arguments, "calc")) {
        if (!strcmp(command, "rollback") && !strcmp(arguments, "snake")) active[SNAKE_SLOT].revision = 0;
        else if (!strcmp(command, "rollback")) { write_text("ERR package"); return; }
    } else active[CALC_SLOT].revision = 1;
    write_text("OK");
}
static struct terminal t = {.write = write_text, .info = info, .color = color, .package = package};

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
    check("halt", "ERR command");
    t.shutdown = shutdown;
    check("halt", "stop");
    check("/halt ", "stop");
    check("reboot", "reset");
    check("/reboot", "reset");
    check("/reboot now", "ERR command");
    check("halt 1", "ERR command");
    check("info 2", "tasks");
    check("/info 3", "heap");
    check("/info 0", "ERR info: 1-3");
    check("info 2 3", "ERR info: 1-3");
    check("/ps", "tasks");
    check("/mem", "heap");
    check("mem", "Offline: server unavailable");
    check("color 0", "OK");
    assert(current == 0);
    check("/color 10", "OK");
    check("color 99", "ERR color");
    check("color x", "ERR color");
    check("color", "ERR color");
    check("/color 3 4", "ERR color");
    check("color -1", "ERR color");
    assert(current == 10);
    check("color 15", "OK");
    assert(current == 15);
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
    seen_package_command[0] = package_arguments[0] = 0;
    check("/rollback calc", "OK\r\nACTIVE calc 0.1.1");
    assert(!strcmp(seen_package_command, "rollback") && !strcmp(package_arguments, "calc"));
    check("/rollback snake", "OK\r\nACTIVE snake 0.1.0");
    assert(!strcmp(seen_package_command, "rollback") && !strcmp(package_arguments, "snake"));
    check("/rollback probe", "ERR package");
    assert(!strcmp(seen_package_command, "rollback") && !strcmp(package_arguments, "probe"));
    check("rollback calc", "Offline: server unavailable");
    for (int i = 0; i < 128; ++i) terminal_feed(&t, ' ');
    check("/info", "ERR input");
    check("add 0 0", "0");
}
