#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "hal/context.h"
#include "hal/early.h"
#include "runtime/package.h"

#define TEST_DIGEST "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
static struct studio_app apps[STUDIO_SLOTS] = {{.id = "counter"}, {.id = "dice"}};
static struct studio_frame *app;
static unsigned transfer, offer, keys, stops, app_rows, mask;
enum { APP_COLOR = 0xf81f };

void vm_init(void) {}
struct vm_usage vm_usage(void) { abort(); }
const struct installed_app *package_info(enum slot slot) { (void)slot; abort(); }
const struct studio_app *package_studio_info(unsigned index)
{
    assert(index < STUDIO_SLOTS);
    return apps[index].info.bytes ? &apps[index] : NULL;
}
int studio_id_valid(const char *id) { return !strcmp(id, "counter") || !strcmp(id, "dice"); }
int studio_open(const char *id, struct studio_frame *f)
{
    assert(!app && studio_id_valid(id));
    if (!apps[!strcmp(id, "dice")].info.bytes) return 0;
    app = f;
    *app = (struct studio_frame){.color = APP_COLOR, .rows = {"test app"}, .serial = 1};
    app_rows = 0;
    return 1;
}
int studio_key_event(unsigned ascii)
{
    assert(app && keys < 4 && ascii == (unsigned)" r r"[keys++]);
    ++app->serial;
    return 1;
}
int studio_close(void) { assert(app); app = NULL; ++stops; return 1; }
int package_offer_pending(void) { return offer; }
int game_open(struct grid_frame *grid) { (void)grid; abort(); }
int game_close(void) { abort(); }
int vm_step(unsigned type, unsigned value) { (void)type; (void)value; abort(); }
int calculate(unsigned op, unsigned operands, int32_t *answer)
{ (void)op; (void)operands; (void)answer; abort(); }
int package_command(const char *cmd, const char *args, struct frame_result *f)
{
    (void)f;
    assert(!app);
    if (!strcmp(cmd, "offer")) {
        assert(!strcmp(args, TEST_DIGEST));
        offer = 1;
        return 3;
    }
    if (!strcmp(cmd, "no")) { offer = transfer = 0; return 1; }
    if (!strcmp(cmd, "begin")) { assert(!*args); transfer = 1; return 1; }
    if (!strcmp(cmd, "chunk")) {
        assert(transfer == 1 && !strcmp(args, "abcd"));
        transfer = 2;
        return 1;
    }
    assert(!strcmp(cmd, "install") && transfer == 2 && studio_id_valid(args));
    unsigned slot = !strcmp(args, "dice");
    apps[slot].info.bytes = slot ? 598 : 443;
    for (unsigned i = 0; i < sizeof apps[slot].info.digest; ++i)
        apps[slot].info.digest[i] = i + slot * 0xe0;
    transfer = 0;
    return 1;
}

extern void kernel_main(const struct early_console *early);

static uintptr_t low[2], high[2];
static void (*tasks[2])(void);
static unsigned started;
static char wire[256];

static void tick(unsigned n)
{
    static int dummy;
    for (unsigned i = 0; i < n; ++i) kernel_tick(&dummy);
}

static void sample(uint32_t switches, uint32_t first, uint32_t second)
{
    (void)first;
    (void)second;
    if (switches == 16) tick(16);
    else assert(switches == 32);
}

static int splash(void) { return 1; }
static unsigned buttons(void) { return mask; }

static void rows(unsigned y, unsigned n, const uint8_t bits[][SCREEN_W / 8], struct ink ink)
{
    (void)y;
    (void)bits;
    if (ink.background == APP_COLOR) app_rows += n;
}

static void write_text(const char *text)
{
    if (!strcmp(text, "App: ASCII keys, q exit\r\n")) assert(app_rows == SCREEN_H);
    assert(strlen(wire) + strlen(text) < sizeof wire);
    strcat(wire, text);
}

static int read_byte(void)
{
#define EMPTY "S04 RAM 0.3\r\n"
#define COUNTER EMPTY "counter 443 " TEST_DIGEST "\r\n"
#define BOTH COUNTER "dice 598 e0e1e2e3e4e5e6e7e8e9eaebecedeeeff0f1f2f3f4f5f6f7f8f9fafbfcfdfeff\r\n"
#define PING "\x1d"
#define OPEN "App: ASCII keys, q exit\r\n"
#define CLOSE "App stopped\r\n> "
    static const struct { const char *in, *out; unsigned button, hold; } steps[] = {
        {"", "> ", 0, 0},
        {PING, EMPTY "> ", 0, 0},
        {"echo " PING "ok\r", "ok\r\n> ", 0, 0},
        {"\x01" PING "\r", "ERR input\r\n> ", 0, 0},
        {"\x0b" PING "\x0b", "", 0, 0},
        {"\x07" PING "\x1b", "", 0, 0},
        {"/offer " TEST_DIGEST "\r", "Calculator | RAM | no permissions\r\nInstall? /yes or /no\r\n> ", 0, 0},
        {PING, "", 0, 0},
        {"/no\r", "OK\r\n> ", 0, 0},
        {"/run counter\r", "ERR app\r\n> ", 0, 0},
        {PING "/begin\r", EMPTY "> OK\r\n> ", 0, 0},
        {PING "/chunk abcd\r", EMPTY "> OK\r\n> ", 0, 0},
        {PING "/install counter\r", EMPTY "> OK\r\n> ", 0, 0},
        {PING "/begin\r/chunk abcd\r/install dice\r", COUNTER "> OK\r\n> OK\r\n> OK\r\n> ", 0, 0},
        {PING "/run counter\r", BOTH "> " OPEN, 0, 0},
        {PING "/begin\r" PING "/chunk 7172\r/install q\r\n/run q\r", "", 0, 0},
        {" rq", CLOSE, 0, 0},
        {PING "/run dice\r", BOTH "> " OPEN, 0, 0},
        {"", "", 1, 3},
        {"", "", 2, 3},
        {"/install ", "", 0, 0},
        {"", CLOSE, 1, 72},
        {"q" PING "\r\n" PING, BOTH "> ", 0, 0},
    };
    static unsigned i, offset;
    if (offset > strlen(steps[i].in)) {
        assert(!strcmp(wire, steps[i].out));
        wire[0] = 0;
        offset = 0;
        if (++i == sizeof steps / sizeof steps[0]) {
            assert(keys == 4 && stops == 2 && !app);
            exit(EXIT_SUCCESS);
        }
    }
    if (!offset && steps[i].button) {
        mask = steps[i].button;
        tick(steps[i].hold);
        mask = 0;
        tick(3);
    }
    unsigned char c = steps[i].in[offset++];
    return c ? c : -1;
}

const char *cpu_platform(void) { return "host"; }
_Noreturn void cpu_shutdown(int reboot) { (void)reboot; __builtin_trap(); }
uint32_t cpu_hz(void) { return 40000000; }
uint32_t cpu_cycles(void) { return 0; }

static void entered(void)
{
    started = 1;
}

static void memory(uint32_t cycles, uint32_t peak, uint32_t remaining, uint32_t largest)
{
    assert(cycles == 10 && peak == 2048 && !remaining && largest == 4080);
}

void *cpu_context(void *stack, size_t size, void (*entry)(void))
{
    static unsigned n;
    assert(started && n < 2 && entry && size >= 128);
    tasks[n] = entry;
    low[n] = (uintptr_t)stack;
    high[n] = low[n] + size;
    assert(high[n] % 16 == 0);
    ++n;
    return stack;
}

_Noreturn void cpu_start(void *frame)
{
    assert(tasks[0] != tasks[1] && tasks[1]);
    assert(high[0] <= low[1] || high[1] <= low[0]);
    assert((uintptr_t)frame == low[0]);
    int a, b, nested_a;
    assert((uintptr_t)kernel_tick(&a) == low[1]);
    assert(kernel_tick(&b) == &a);
    assert(kernel_tick(&nested_a) == &b);
    assert(kernel_tick(&b) == &nested_a);
    tick(12);
    tasks[1]();
    abort();
}

int main(void)
{
    const struct early_console console = {
        .entered = entered, .memory = memory, .sample = sample, .splash = splash,
        .read_byte = read_byte, .write_text = write_text, .rows = rows, .buttons = buttons,
    };
    kernel_main(&console);
    return EXIT_FAILURE;
}
