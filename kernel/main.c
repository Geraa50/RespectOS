#include "hal/early.h"
#include "hal/context.h"
#include "shell/terminal.h"
#include "graphics/console.h"

static _Alignas(16) uint8_t stacks[2][2048];
static void *frames[2];
static volatile uint32_t counts[2], switches;
static const struct early_console *console;
static int lcd;
extern int heap_probe(const struct early_console *early);

static void first(void)
{
    for (;;) ++counts[0];
}

static void output(const char *text)
{
    console->write_text(text);
    if (lcd) screen_output(text);
}

static void info(void)
{
    char value[9];
    uint32_t n = switches;
    for (int i = 7; i >= 0; --i, n >>= 4) value[i] = "0123456789abcdef"[n & 15];
    value[8] = 0;
    output("RespectOS dev | CPU=1 tasks=2 switches=0x");
    output(value);
}

static void second(void)
{
    uint32_t last = 0;
    unsigned samples = 0;
    static struct terminal term;
    int redraw = 0;
    term.write = output;
    term.prompt = console->write_text;
    term.info = info;
    for (;;) {
        ++counts[1];
        if (samples == 2) {
            int c = console->read_byte();
            if (c >= 0) {
                terminal_feed(&term, c);
                redraw = lcd;
            } else if (redraw) {
                screen_flush(term.line, term.length);
                redraw = 0;
            }
            continue;
        }
        uint32_t now = switches;
        if (now - last >= 16) {
            last = now;
            console->sample(now, counts[0], counts[1]);
            if (++samples == 2) {
                if (lcd) {
                    screen_start(console->rows);
                    term.submitted = screen_command;
                    screen_output("RespectOS ready. Type help.\n");
                    screen_flush(term.line, 0);
                }
                console->write_text("> ");
            }
        }
    }
}

void *kernel_tick(void *frame)
{
    uint32_t current = switches & 1u;
    frames[current] = frame;
    ++switches;
    return frames[current ^ 1u];
}

void kernel_main(const struct early_console *early)
{
    console = early;
    console->entered();
    if (!heap_probe(console)) return;
    if (console->splash) lcd = console->splash();
    frames[0] = cpu_context(stacks[0], sizeof stacks[0], first);
    frames[1] = cpu_context(stacks[1], sizeof stacks[1], second);
    cpu_start(frames[0]);
}
