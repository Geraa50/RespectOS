#include "terminal.h"
#include "runtime/package.h"

/* The shell also runs in host tests without the package runtime. */
extern const struct installed_app *package_info(enum slot slot) __attribute__((weak));

static int equal(const char *s, const char *word)
{
    while (*s && *s == *word) { ++s; ++word; }
    return *s == *word;
}

static char *spaces(char *s)
{
    while (*s == ' ') ++s;
    return s;
}

static int number(char **input, int32_t *out)
{
    char *p = spaces(*input);
    int negative = *p == '-';
    if (negative || *p == '+') ++p;
    if (*p < '0' || *p > '9') return 0;
    uint32_t n = 0;
    while (*p >= '0' && *p <= '9') {
        unsigned digit = *p++ - '0';
        if (n > 214748364u || (n == 214748364u && digit > 7u + negative)) return 0;
        n = n * 10 + digit;
    }
    if (*p && *p != ' ') return 0;
    *input = spaces(p);
    *out = n == 2147483648u ? INT32_MIN : negative ? -(int32_t)n : (int32_t)n;
    return 1;
}

static void arithmetic(struct terminal *t, char *args, int calc)
{
    int32_t a, b, sum;
    if (calc) {
        if (!number(&args, &a) || !args[0] || args[1] != ' ') goto invalid;
        unsigned op = *args++;
        if (!number(&args, &b) || *args || a < INT16_MIN || a > INT16_MAX ||
            b < INT16_MIN || b > INT16_MAX || !t->calculate ||
            !t->calculate(op, ((uint32_t)a << 16) | (uint16_t)b, &sum)) {
invalid:
            t->write("ERR calc");
            return;
        }
    } else if (!number(&args, &a) || !number(&args, &b) || *args ||
        (b > 0 && a > INT32_MAX - b) || (b < 0 && a < INT32_MIN - b)) {
        t->write("ERR add");
        return;
    } else sum = a + b;
    uint32_t n = sum < 0 ? 0u - (uint32_t)sum : (uint32_t)sum;
    char text[12];
    char *p = text + sizeof text;
    *--p = 0;
    do { *--p = '0' + n % 10; n /= 10; } while (n);
    if (sum < 0) *--p = '-';
    t->write(p);
}

static void active_version(struct terminal *t, const char *args)
{
    enum slot slot;
    const char *name;

    if (equal(args, "calc")) slot = CALC_SLOT;
    else if (equal(args, "snake")) slot = SNAKE_SLOT;
    else return;
    name = slot == CALC_SLOT ? "calc" : "snake";
    if (!package_info) return;
    const struct installed_app *app = package_info(slot);

    t->write("\r\nACTIVE ");
    t->write(name);
    if (!app || !app->bytes) {
        t->write(" -");
        return;
    }
    t->write(" 0.1.");
    char number[11];
    char *p = number + sizeof number;
    uint32_t revision = app->revision;
    *--p = 0;
    do { *--p = '0' + revision % 10; revision /= 10; } while (revision);
    t->write(p);
}

static void execute(struct terminal *t)
{
    char *cmd = spaces(t->line);
    int slash = *cmd == '/';
    cmd += slash;
    char *args = cmd;
    while (*args && *args != ' ') ++args;
    if (*args) *args++ = 0;
    if (equal(cmd, "echo")) t->write(args);
    else if (equal(cmd, "add")) arithmetic(t, args, 0);
    else if (slash && equal(cmd, "calc")) arithmetic(t, args, 1);
#ifndef RESPECT_STUDIO_S01
    else if (slash && equal(cmd, "ai") && *spaces(args)) {
        t->write("AI ");
        t->write(spaces(args));
    }
#endif
    else if (equal(cmd, "color")) {
        int32_t index;
        if (!number(&args, &index) || *args || index < 0 || index > 15 || !t->color)
            t->write("ERR color");
        else {
            t->color(index);
            t->write("OK");
        }
    }
    else if (equal(cmd, "help")) {
        t->write("help clear echo info add color\r\nreboot halt");
#ifdef RESPECT_STUDIO_S01
        t->write("\r\n/mode local | /mode ai | /ai <text> (CardKB2)");
#else
        if (t->package) t->write("\r\n/studio-apps | /run <id>");
#endif
    }
    else if (equal(cmd, "reboot") || equal(cmd, "halt")) {
        if (*spaces(args) || !t->shutdown) t->write("ERR command");
        else t->shutdown(equal(cmd, "reboot"));
    }
    else if (equal(cmd, "clear")) t->write("\033[2J\033[H");
    else if (equal(cmd, "info")) {
        int32_t page = 1;
        if (*spaces(args) && (!number(&args, &page) || *args || page < 1 || page > 3))
            t->write("ERR info: 1-3");
        else t->info(page);
    }
    else if (slash && equal(cmd, "ps") && !*spaces(args)) t->info(2);
    else if (slash && equal(cmd, "mem") && !*spaces(args)) t->info(3);
    else if (slash && t->package && (equal(cmd, "offer") || equal(cmd, "game-offer") || equal(cmd, "yes") ||
             equal(cmd, "no") || equal(cmd, "begin") || equal(cmd, "chunk") ||
             equal(cmd, "install") || equal(cmd, "rollback") || equal(cmd, "run"))) {
        t->package(cmd, args);
        if (equal(cmd, "rollback")) active_version(t, args);
    }
#ifdef RESPECT_STUDIO_S01
    else if (t->studio && t->studio(t->studio_ctx, cmd, args, slash)) return;
#endif
    else if (slash) t->write("ERR command");
    else if (*cmd) t->write("Offline: server unavailable");
}

static int valid_utf8(const uint8_t *p)
{
    while (*p) {
        unsigned lead = *p++;
        if (lead < 128) continue;
        if (lead < 0xc2 || lead > 0xf4) return 0;
        if ((lead == 0xe0 && *p < 0xa0) || (lead == 0xed && *p >= 0xa0) ||
            (lead == 0xf0 && *p < 0x90) || (lead == 0xf4 && *p >= 0x90)) return 0;
        unsigned more = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        while (more--) if ((*p++ & 0xc0) != 0x80) return 0;
    }
    return 1;
}

void terminal_feed(struct terminal *t, uint8_t c)
{
    int skip = t->cr && c == '\n';
    t->cr = c == '\r';
    if (skip) return;
    if (c == '\r' || c == '\n') {
        int game = TERMINAL_GAME_UNHANDLED;
        t->line[t->length] = 0;
        if (t->rejected || !valid_utf8((const uint8_t *)t->line)) t->write("ERR input");
        else {
            if (t->game) game = t->game(t->line);
            if (game == TERMINAL_GAME_UNHANDLED) {
                if (t->submitted) t->submitted(t->line);
                execute(t);
            }
        }
        t->length = t->rejected = 0;
        if (game == TERMINAL_GAME_STARTED) return;
        t->write("\r\n");
        if (t->prompt) t->prompt("> ");
        else t->write("> ");
    } else if (c == 8 || c == 127) {
        if (t->length)
            while (((uint8_t)t->line[--t->length] & 0xc0) == 0x80 && t->length) {}
    } else if (c < 32 || t->length == sizeof t->line - 1) {
        t->rejected = 1;
    } else t->line[t->length++] = c;
}
