#include "hal/early.h"
#include "hal/context.h"
#include "shell/terminal.h"
#include "shell/input.h"
#include "graphics/console.h"
#include "graphics/grid.h"
#include "heap.h"
#include "runtime/package.h"
#ifdef KERNEL
#include "arch/xtensa/watchdog.h"
#include "hal/cardkb2.h"
#include "kernel/cardkb2_poll.h"
#endif
#ifdef RESPECT_STORAGE
#include "hal/storage.h"
#include "kernel/package_storage.h"
#endif
#include <string.h>
#ifdef RESPECT_STUDIO_S01
#if defined(RESPECT_STORAGE) || defined(RESPECT_STORAGE_WRITE)
#error Studio S01 is RAM-only
#endif
#include "kernel/studio_s01.h"
static struct studio_s01 studio;
#endif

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
#ifdef KERNEL
    uint32_t fed_switch = switches;
#endif
    for (;;) {
        ++counts[0];
#ifdef KERNEL
        if (switches != fed_switch) {
            fed_switch = switches;
            tg0_feed();
        }
#endif
    }
}

static void output(const char *text)
{
#ifdef RESPECT_STUDIO_S01
    studio_text(&studio, text);
#else
    console->write_text(text);
#endif
    if (lcd) screen_output(text);
}

static char *decimal(char value[11], uint32_t n)
{
    char *p = value + 11;
    *--p = 0;
    do { *--p = '0' + n % 10; n /= 10; } while (n);
    return p;
}

static void metric(const char *label, uint32_t n)
{
    char value[11];
    output(label);
    output(decimal(value, n));
}

static void hex_digest(char *out, const uint8_t *digest, unsigned size)
{
    static const char hex[] = "0123456789abcdef";
    for (unsigned j = 0; j < size; ++j) {
        *out++ = hex[digest[j] >> 4];
        *out++ = hex[digest[j] & 15];
    }
    *out = 0;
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

#ifdef KERNEL
static struct cardkb2_poll keyboard;
#endif

#ifndef RESPECT_STUDIO_S01
static void package(const char *cmd, const char *args)
{
    struct frame_result f;
#ifdef RESPECT_STORAGE
    int status = kernel_package_command(cmd, args, &f);
#else
    int status = package_command(cmd, args, &f);
#endif
    if (status == 3 || status == 4) {
        output(status == 3 ? "Calculator" : "Snake");
        output(" | RAM | no permissions\r\nInstall? /yes or /no");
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
#endif

#ifdef RESPECT_STORAGE
static void run_calculator(void)
{
    int32_t answer;
    if (!calculate('+', (6u << 16) | 7, &answer)) {
        output("ERR calc");
        return;
    }
    output("calc 6 + 7 = ");
    metric("", (uint32_t)answer);
    output("\r\n");
    if (!calculate('^', (7u << 16) | 2, &answer)) {
        output("ERR calc");
        return;
    }
    output("calc 7 ^ 2 = ");
    metric("", (uint32_t)answer);
    output("\r\n");
}

static int game_line(const char *line);

static int storage_menu_action(struct input_state *input, enum action event)
{
    if (!input->menu) return 0;
    if (event == MENU) {
        input_action(input, BACK);
        run_calculator();
        return 1;
    }
    if (event == LAYOUT) {
        input_action(input, BACK);
        game_line("/snake");
        return 1;
    }
    if (event == BACK) {
        input_action(input, event);
        return 1;
    }
    return 1;
}
#endif

static struct grid_frame grid;
static int playing;
static uint32_t last_move;

static void render_grid(int first_frame)
{
    if (lcd) grid_render(console->rows, &grid, first_frame);
}

static void leave_game(void)
{
    playing = 0;
    if (lcd) screen_restore();
    output(game_close() ? "Snake stopped" : "ERR snake");
}

static void game_event(unsigned type, unsigned key)
{
    unsigned before = grid.serial;
    if (!vm_step(type, key)) leave_game();
    else if (grid.serial != before) render_grid(0);
}

static void list_apps(void)
{
    static const char *const names[] = {"probe", "calc", "snake"};
    output("RAM apps | WASM bytes");
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        const struct installed_app *app = package_info(i);
        output("\r\n");
        output(names[i]);
        if (!app->bytes) { output(" -"); continue; }
        metric(" 0.1.", app->revision);
        metric(" ", app->bytes);
        char digest[66] = " ";
        hex_digest(digest + 1, app->digest, sizeof app->digest);
#ifdef RESPECT_STUDIO_S01
        studio_text(&studio, digest);
#else
        console->write_text(digest);
#endif
        digest[9] = 0;
        if (lcd) screen_output(digest);
    }
}

static void usb_text(const char *text)
{
#ifdef RESPECT_STUDIO_S01
    studio_text(&studio, text);
#else
    console->write_text(text);
#endif
}

#ifndef RESPECT_STUDIO_S01
static struct studio_frame app_frame;
static int running_app;

static void render_app(void)
{
    if (lcd) screen_studio(&app_frame);
    else for (unsigned i = 0; i < STUDIO_ROWS; ++i) {
        usb_text(app_frame.rows[i]);
        usb_text("\r\n");
    }
}

static void leave_app(int ok)
{
    running_app = 0;
    if (lcd) screen_restore();
    output(ok ? "App stopped\r\n" : "ERR app\r\n");
    usb_text("> ");
}

static void app_key(int c)
{
    if (c == 'q') leave_app(studio_close());
    else if (c >= 32 && c <= 126) {
        unsigned serial = app_frame.serial;
        if (!studio_key_event(c)) leave_app(0);
        else if (app_frame.serial != serial) render_app();
    }
}

#if !defined(RESPECT_STORAGE) && !defined(RESPECT_STORAGE_WRITE)
static char *append_text(char *out, const char *text)
{
    size_t n = strlen(text);
    memcpy(out, text, n);
    return out + n;
}

static void studio_ram_inventory(void)
{
    static const char header[] = "S04 RAM 0.3\r\n";
    char reply[sizeof header + STUDIO_SLOTS * (STUDIO_ID_MAX + 1 + 10 + 1 + 64 + 2)
               + sizeof "> " - 1];
    char *out = append_text(reply, header);
    for (unsigned i = 0; i < STUDIO_SLOTS; ++i) {
        const struct studio_app *app = package_studio_info(i);
        if (!app) continue;
        char value[11];
        out = append_text(out, app->id);
        *out++ = ' ';
        out = append_text(out, decimal(value, app->info.bytes));
        *out++ = ' ';
        hex_digest(out, app->info.digest, sizeof app->info.digest);
        out += 2 * sizeof app->info.digest;
        out = append_text(out, "\r\n");
    }
    *append_text(out, "> ") = 0;
    usb_text(reply);
}

static int studio_ram_usb(const struct terminal *term, const struct input_state *input, int c)
{
    static enum { NO_LINE, DISCARD_LINE, DISCARD_LF } discard;
    if (discard == DISCARD_LINE || (running_app && c == '/')) {
        /* Finish discarding even if a local key closed the app mid-line. */
        discard = c == '\r' ? DISCARD_LF : c == '\n' ? NO_LINE : DISCARD_LINE;
        return 1;
    }
    if (c == 0x1d) {
        if (!running_app && !playing && !showing_frame && !input->menu && !input->russian &&
            !term->length && !term->rejected && !package_offer_pending())
            studio_ram_inventory();
        return 1;
    }
    int skip = discard == DISCARD_LF && c == '\n';
    discard = NO_LINE;
    return skip;
}
#endif

static int studio_line(const char *line)
{
    if (!strcmp(line, "/studio-apps")) {
        output("RAM apps | SDK 0.3 | WASM bytes");
        for (unsigned i = 0; i < STUDIO_SLOTS; ++i) {
            const struct studio_app *app = package_studio_info(i);
            if (!app) continue;
            output("\r\n");
            output(app->id);
            metric(" ", app->info.bytes);
        }
        return 1;
    }
    static const char run[] = "/run ";
    for (unsigned i = 0; i < sizeof run - 1; ++i)
        if (line[i] != run[i]) return 0;
    const char *id = line + sizeof run - 1;
    if (!studio_id_valid(id)) return 0;
    running_app = studio_open(id, &app_frame);
    if (!running_app) {
        output("ERR app");
        return TERMINAL_GAME_HANDLED;
    }
    render_app();
    usb_text("App: ASCII keys, q exit\r\n");
    return TERMINAL_GAME_STARTED;
}
#endif

static int game_line(const char *line)
{
    if (!strcmp(line, "/apps")) { list_apps(); return 1; }
    if (!strcmp(line, "/vmem")) {
        struct vm_usage u = vm_usage();
        output("WASM owner 1 | bytes");
        metric("\r\nArena: ", u.capacity);
        metric("\r\nLive: ", u.live);
        metric("\r\nBlocks: ", u.blocks);
        metric("\r\nPeak: ", u.peak);
        metric("\r\nFree: ", u.available);
        metric("\r\nLargest: ", u.largest);
        metric("\r\nReclaimed: ", u.reclaimed);
        return 1;
    }
    if (!playing) {
#ifndef RESPECT_STUDIO_S01
        int handled = studio_line(line);
        if (handled) return handled;
#endif
        if (strcmp(line, "/snake")) return 0;
        playing = game_open(&grid);
        if (!playing) { output("ERR snake"); return 1; }
        render_grid(1);
        last_move = switches;
        usb_text("Snake: a/d turn, r restart, q exit");
    } else if (!strcmp(line, "q")) leave_game();
    else if (!strcmp(line, "?")) {
        metric("Frame: ", grid.serial);
        for (unsigned y = 0; y < GRID_H; ++y)
            for (unsigned x = 0; x < GRID_W; ++x)
                if (grid.cells[y][x] == 2) {
                    metric(" x: ", x);
                    metric(" y: ", y);
                    return 1;
                }
    } else if (!strcmp(line, "a") || !strcmp(line, "d") || !strcmp(line, "r")) {
        game_event(3, *line);
        if (playing) usb_text("OK");
    } else usb_text("ERR key");
    return 1;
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

#ifdef RESPECT_STUDIO_S01
static void studio_terminal_screen(struct input_state *input)
{
    if (input->menu) {
        input_action(input, BACK);
        screen_mode(0, input->russian);
    }
    if (showing_frame) {
        screen_restore();
        showing_frame = 0;
    }
}

static int studio_pair_lcd(void *ctx, const char *code)
{
    if (!lcd || playing) return 0;
    studio_terminal_screen(ctx);
    if (code) screen_pair_code(code);
    else {
        screen_mode(0, ((struct input_state *)ctx)->russian);
        screen_restore();
        screen_flush(studio.term->line, studio.term->length);
    }
    return 1;
}

static int studio_show_lcd(void *ctx, const char *text)
{
    if (!lcd || playing) return 0;
    studio_terminal_screen(ctx);
    screen_output("\n");
    screen_output(text);
    screen_output("\n");
    /* This returns only after the row writer finishes the software SPI transfer. */
    screen_flush(studio.term->line, studio.term->length);
    return 1;
}

static void studio_notice(void *ctx, const char *text)
{
    (void)ctx;
    output("\r\nERR ");
    output(text);
    output("\r\n");
    if (lcd && !playing && studio.rosp.pairing != ROSP_WAIT_KEY)
        screen_flush(studio.term->line, studio.term->length);
}

static uint32_t studio_clock(void)
{
    static uint32_t prev, ms, fraction;
    uint32_t now = cpu_cycles(), delta = now - prev;
    uint32_t per_ms = hz >= 1000 ? hz / 1000 : 240000;
    prev = now;
    ms += delta / per_ms;
    fraction += delta % per_ms;
    if (fraction >= per_ms) { fraction -= per_ms; ++ms; }
    return ms;
}
#endif

static void second(void)
{
    uint32_t last = 0;
    unsigned samples = 0;
    static struct terminal term;
    static struct input_state input;
    int redraw = 0;
    term.write = output;
    term.prompt = usb_text;
    term.color = screen_color;
    term.info = info;
    term.shutdown = shutdown;
#ifdef RESPECT_STUDIO_S01
    studio_init(&studio, &term, (struct rosp_io){.ctx = &input, .pair = studio_pair_lcd,
                .show = studio_show_lcd, .notice = studio_notice});
#else
    term.package = package;
#endif
    term.calculate = calculate;
    term.game = game_line;
    vm_init();
#ifdef RESPECT_STORAGE
    uint8_t bytes[64];
    uint32_t crc = 0xffffffffu;
    int crc_ok = 1;
    for (uint32_t off = 0; off < 32768; off += sizeof bytes) {
        if (!flash_read(board_storage(), off, bytes, sizeof bytes)) {
            crc_ok = 0;
            break;
        }
        for (unsigned i = 0; i < sizeof bytes; ++i) {
            crc ^= bytes[i];
            for (unsigned bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    }
    if (crc_ok) {
        metric("SPI CRC32: ", ~crc);
        output("\r\n");
    } else output("SPI CRC32: read error\r\n");
    kernel_package_storage_init();
    output(kernel_package_restore(CALC_SLOT) ? "Storage calc: restored\r\n" : "Storage calc: unavailable\r\n");
    output(kernel_package_restore(SNAKE_SLOT) ? "Storage snake: restored\r\n" : "Storage snake: unavailable\r\n");
#endif
    for (;;) {
        ++counts[1];
        if (samples == 2) {
#ifdef RESPECT_STUDIO_S01
            studio_tick(&studio, studio_clock());
            studio_pump(&studio, console->write_packet);
#endif
            if (playing && switches - last_move >= 32) {
                last_move = switches;
                game_event(2, 0);
                if (!playing) redraw = lcd;
            }
            unsigned menu = input.menu, ru = input.russian;
            if (tail != head) {
                showing_frame = 0;
                enum action event = events[tail % 8];
                ++tail;
#ifdef RESPECT_STUDIO_S01
                if (studio.rosp.pairing == ROSP_WAIT_KEY) continue;
#endif
#ifndef RESPECT_STUDIO_S01
                if (running_app) {
                    if (event == BACK) leave_app(studio_close());
                    else if (event == MENU) app_key(' ');
                    else if (event == LAYOUT) app_key('r');
                } else
#endif
                if (!playing) {
#ifdef RESPECT_STORAGE
                    if (!storage_menu_action(&input, event)) {
                        input_action(&input, event);
                        if (!menu && input.menu)
                            output("Menu: A calc 6+7 and 7^2 | B Snake\r\n");
                    }
#else
                    input_action(&input, event);
#endif
                }
                else if (event == BACK) leave_game();
                else game_event(3, event == MENU ? 'a' : 'd');
            } else {
#ifdef RESPECT_STUDIO_S01
                int c = cardkb2_poll_key(&keyboard, cpu_cycles, cardkb2_read,
                                         &switches, cardkb2_bus_clear);
                enum studio_source source = c ? STUDIO_CARD : STUDIO_USB;
                if (!c) {
                    c = console->read_byte();
                    if (c >= 0 && rosp_usb(&studio.rosp, c, studio.now)) continue;
                    if (cardkb2_poll_probe(&keyboard, c, usb_text)) continue;
                }
#elif !defined(RESPECT_STORAGE) && !defined(RESPECT_STORAGE_WRITE)
                int usb = 1;
#ifdef KERNEL
                int c = cardkb2_poll_input_source(&keyboard, cpu_cycles, cardkb2_read,
                                                  console->read_byte, console->write_text, &usb);
#else
                int c = console->read_byte();
#endif
                if (c >= 0 && usb && studio_ram_usb(&term, &input, c)) continue;
#elif defined(KERNEL)
                int c = cardkb2_poll_input(&keyboard, cpu_cycles, cardkb2_read,
                                           console->read_byte, console->write_text);
#else
                int c = console->read_byte();
#endif
                if (c < 0) {
#ifdef RESPECT_STUDIO_S01
                    if (studio.rosp.pairing == ROSP_WAIT_KEY) continue;
#endif
                    if (redraw && !showing_frame && !playing
#ifndef RESPECT_STUDIO_S01
                        && !running_app
#endif
                        ) screen_flush(term.line, term.length);
                    redraw = 0;
                    continue;
                }
                if (showing_frame && (c != '\n' || !term.cr)) {
                    screen_restore();
                    showing_frame = 0;
                }
#ifdef RESPECT_STUDIO_S01
                studio_key(&studio, &input, source, c, playing);
#else
                if (running_app) app_key(c);
                else if (playing) terminal_feed(&term, c);
                else input_byte(&input, &term, c);
#endif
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
                usb_text("> ");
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
#ifdef KERNEL
    tg0_feed();
#endif
    hz = cpu_hz();
    previous = cpu_cycles();
    console = early;
    console->entered();
    if (!heap_init(&pool, arena, sizeof arena / sizeof arena[0]) || !heap_probe(console, &pool)) return;
    if (console->splash) lcd = console->splash();
#ifdef KERNEL
    uint32_t cycles_per_us = hz ? hz / 1000000u + (hz % 1000000u != 0) : 240u;
    cardkb2_init(cycles_per_us);
    cardkb2_poll_init(&keyboard, cpu_cycles(), cycles_per_us);
#endif
    frames[0] = cpu_context(counter_stack, sizeof counter_stack, first);
    frames[1] = cpu_context(terminal_stack, sizeof terminal_stack, second);
    cpu_start(frames[0]);
}
