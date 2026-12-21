#include <assert.h>
#include <stdlib.h>
#include "hal/context.h"
#include "hal/early.h"
#include "runtime/package.h"

void vm_init(void) {}
struct vm_usage vm_usage(void) { abort(); }
const struct installed_app *package_info(enum slot slot) { (void)slot; abort(); }
int game_open(struct grid_frame *grid) { (void)grid; abort(); }
int game_close(void) { abort(); }
int vm_step(unsigned type, unsigned value) { (void)type; (void)value; abort(); }
int calculate(unsigned op, unsigned operands, int32_t *answer)
{ (void)op; (void)operands; (void)answer; abort(); }
int package_command(const char *cmd, const char *args, struct frame_result *f)
{ (void)cmd; (void)args; (void)f; abort(); }

extern void kernel_main(const struct early_console *early);

static uintptr_t low[2], high[2];
static void (*tasks[2])(void);
static unsigned started;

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
    exit(EXIT_SUCCESS);
}

int main(void)
{
    const struct early_console console = {.entered = entered, .memory = memory};
    kernel_main(&console);
    return EXIT_FAILURE;
}
