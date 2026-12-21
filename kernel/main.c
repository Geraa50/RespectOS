#include "hal/early.h"
#include "hal/context.h"
#include "shell/terminal.h"
#include "shell/input.h"
#include "graphics/console.h"
#include "heap.h"
#include "runtime/package.h"

static _Alignas(16) uint8_t counter_stack[2048], terminal_stack[16384];
static void *frames[2];
static volatile uint32_t counts[2], switches;
static const struct early_console *console;
static int lcd;
static int showing_frame;
static volatile unsigned head, tail;
static volatile enum action events[8];
static heap_cell arena[256];
static struct heap pool;
static uint32_t hz, previous, remainder;
static volatile uint32_t seconds;
extern int heap_probe(const struct early_console *early, struct heap *pool);

static void first(void)
{
    for (;;) ++counts[0];
}

static void output(const char *text)
{
    console->write_text(text);
    if (lcd) screen_output(text);
}

static void metric(const char *label, uint32_t n)
{
    char value[11];
    char *p = value + sizeof value;
    *--p = 0;
    do { *--p = '0' + n % 10; n /= 10; } while (n);
    output(label);
    output(p);
}

static void info(unsigned page)
{
    if (page == 1) {
        output("RespectOS dev  [1/3]\r\n");
        output(cpu_platform());
        if (hz) {
            metric("\r\nCPU Hz: ", hz);
            metric("\r\nUptime s: ", seconds);
        } else output("\r\nCPU Hz: n/a\r\nUptime s: n/a");
        output("\r\nActive cores: 1 | USB Serial/JTAG");
        output("\r\nWi-Fi: off | Battery: n/a");
        output("\r\nFS: n/a | WASM: Wasm3 RAM");
        output("\r\ninfo 2: tasks  info 3: heap");
    } else if (page == 2) {
        uint32_t a = counts[0], b = counts[1], ticks = switches;
        output("Tasks  [2/3]");
        metric("\r\nTasks: ", sizeof frames / sizeof frames[0]);
        metric("\r\nSwitches: ", ticks);
        metric("\r\nA counter: ", a);
        metric("\r\nB terminal: ", b);
        metric("\r\nStack A: ", sizeof counter_stack);
        metric(" B: ", sizeof terminal_stack);
    } else {
        struct space space = heap_space(&pool);
        output("Heap bytes  [3/3]");
        metric("\r\nArena: ", sizeof arena);
        metric("\r\nFree: ", space.available);
        metric("\r\nLargest: ", space.largest);
        metric("\r\nProbe owner 1 peak: ", pool.owners[1].peak);
        metric("\r\nProbe owner 1 live: ", pool.owners[1].bytes);
        output("\r\nPSRAM: not initialized");
    }
}

static void poll_buttons(void)
{
    static struct key_state keys[2];
    if (!console->buttons) return;
    unsigned mask = console->buttons();
    for (unsigned i = 0; i < 2; ++i) {
        enum action event = key_tick(&keys[i], mask & (1u << i), i ? LAYOUT : MENU);
        if (event != NONE && head - tail < 8) {
            events[head % 8] = event;
            ++head;
        }
    }
}

static void package(const char *cmd, const char *args)
{
    struct frame_result f;
    int status = package_command(cmd, args, &f);
    if (status == 3) {
        output("Calculator | RAM | no permissions\r\nInstall? /yes or /no");
        return;
    }
    if (status != 2) { output(status ? "OK" : "ERR package"); return; }
    metric("WASM present: ", f.count);
    metric(" RGB565: ", f.color);
    if (lcd) {
        static const uint8_t blank[1][SCREEN_W / 8];
        for (unsigned y = 0; y < SCREEN_H; ++y)
            console->rows(y, 1, blank, (struct ink){f.color, f.color});
        showing_frame = 1;
    }
}

static void submitted(const char *line)
{
    static const char prefix[] = "/chunk ";
    for (unsigned i = 0; prefix[i]; ++i)
        if (line[i] != prefix[i]) { screen_command(line); return; }
}

static void shutdown(int reboot)
{
    output(reboot ? "Rebooting. RAM session ends.\r\n" : "Halted. Press hardware reset.\r\n");
    if (lcd) screen_flush("", 0);
    cpu_shutdown(reboot);
}

static void second(void)
{
    uint32_t last = 0;
    unsigned samples = 0;
    static struct terminal term;
    static struct input_state input;
    int redraw = 0;
    term.write = output;
    term.prompt = console->write_text;
    term.color = screen_color;
    term.info = info;
    term.shutdown = shutdown;
    term.package = package;
    term.calculate = calculate;
    vm_init();
    for (;;) {
        ++counts[1];
        if (samples == 2) {
            unsigned menu = input.menu, ru = input.russian;
            if (tail != head) {
                showing_frame = 0;
                enum action event = events[tail % 8];
                ++tail;
                input_action(&input, event);
            } else {
                int c = console->read_byte();
                if (c < 0) {
                    if (redraw && !showing_frame) screen_flush(term.line, term.length);
                    redraw = 0;
                    continue;
                }
                if (c != '\n' || !term.cr) showing_frame = 0;
                input_byte(&input, &term, c);
            }
            if (lcd && (menu != input.menu || ru != input.russian))
                screen_mode(input.menu, input.russian);
            redraw = lcd;
            continue;
        }
        uint32_t now = switches;
        if (now - last >= 16) {
            last = now;
            console->sample(now, counts[0], counts[1]);
            if (++samples == 2) {
                if (lcd) {
                    screen_start(console->rows);
                    term.submitted = submitted;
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
    uint32_t now = cpu_cycles();
    remainder += now - previous;
    previous = now;
    while (hz && remainder >= hz) {
        remainder -= hz;
        ++seconds;
    }
    poll_buttons();
    uint32_t current = switches & 1u;
    frames[current] = frame;
    ++switches;
    return frames[current ^ 1u];
}

void kernel_main(const struct early_console *early)
{
    hz = cpu_hz();
    previous = cpu_cycles();
    console = early;
    console->entered();
    if (!heap_init(&pool, arena, sizeof arena / sizeof arena[0]) || !heap_probe(console, &pool)) return;
    if (console->splash) lcd = console->splash();
    frames[0] = cpu_context(counter_stack, sizeof counter_stack, first);
    frames[1] = cpu_context(terminal_stack, sizeof terminal_stack, second);
    cpu_start(frames[0]);
}
