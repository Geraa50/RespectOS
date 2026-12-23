#include "hal/early.h"
#include "hal/context.h"
#include "shell/terminal.h"
#include "shell/input.h"
#include "graphics/console.h"
#include "heap.h"
#include "runtime/package.h"
#include "arch/xtensa/watchdog.h"
#ifdef RESPECT_STORAGE
#include "hal/storage.h"
#endif
#include <string.h>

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
    uint32_t fed_switch = switches;
    for (;;) {
        ++counts[0];
        if (switches != fed_switch) {
            fed_switch = switches;
            tg0_feed();
        }
    }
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
    static uint8_t previous_grid[GRID_H][GRID_W];
    static const uint8_t sprites[][8] = {
        {0}, {0,60,126,126,126,126,60,0}, {60,126,219,219,255,255,126,60},
        {16,8,54,127,127,127,54,0}, {129,66,36,24,24,36,66,129},
        {0,0,126,126,126,126,0,0}, {0,0,0,24,24,0,0,0}
    };
    if (!lcd) return;
    uint8_t rows[8][GRID_W] = {0};
    struct ink ink = {0xffff, 0};
    if (first_frame) console->rows(128, 7, rows, ink);
    for (unsigned y = 0; y < GRID_H; ++y) {
        if (!first_frame && !memcmp(previous_grid[y], grid.cells[y], GRID_W)) continue;
        for (unsigned x = 0; x < GRID_W; ++x) {
            unsigned cell = grid.cells[y][x];
            if (cell >= sizeof sprites / sizeof sprites[0]) cell = 0;
            for (unsigned j = 0; j < 8; ++j) rows[j][x] = sprites[cell][j];
        }
        console->rows(8 * y, 8, rows, ink);
        memcpy(previous_grid[y], grid.cells[y], GRID_W);
    }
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
    static const char hex[] = "0123456789abcdef";
    output("RAM apps | WASM bytes");
    for (unsigned i = 0; i < SLOT_COUNT; ++i) {
        const struct installed_app *app = package_info(i);
        output("\r\n");
        output(names[i]);
        if (!app->bytes) { output(" -"); continue; }
        metric(" 0.1.", app->revision);
        metric(" ", app->bytes);
        char digest[66] = " ";
        for (unsigned j = 0; j < sizeof app->digest; ++j) {
            digest[2*j + 1] = hex[app->digest[j] >> 4];
            digest[2*j + 2] = hex[app->digest[j] & 15];
        }
        console->write_text(digest);
        digest[9] = 0;
        if (lcd) screen_output(digest);
    }
}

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
        if (strcmp(line, "/snake")) return 0;
        playing = game_open(&grid);
        if (!playing) { output("ERR snake"); return 1; }
        render_grid(1);
        last_move = switches;
        console->write_text("Snake: a/d turn, r restart, q exit");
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
        if (playing) console->write_text("OK");
    } else console->write_text("ERR key");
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
    package_storage(board_storage());
    output(package_restore(CALC_SLOT) ? "Storage calc: restored\r\n" : "Storage calc: unavailable\r\n");
    output(package_restore(SNAKE_SLOT) ? "Storage snake: restored\r\n" : "Storage snake: unavailable\r\n");
#endif
    for (;;) {
        ++counts[1];
        if (samples == 2) {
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
                int c = console->read_byte();
                if (c < 0) {
                    if (redraw && !showing_frame && !playing) screen_flush(term.line, term.length);
                    redraw = 0;
                    continue;
                }
                if (showing_frame && (c != '\n' || !term.cr)) {
                    screen_restore();
                    showing_frame = 0;
                }
                if (playing) terminal_feed(&term, c);
                else input_byte(&input, &term, c);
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
    tg0_feed();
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
