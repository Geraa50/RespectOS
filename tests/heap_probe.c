#include "kernel/heap.h"
#include "hal/early.h"

static int cycle(struct heap *pool)
{
    void *a = heap_alloc(pool, 1, 1024);
    void *b = heap_alloc(pool, 1, 1024);
    volatile uint8_t *guard = heap_alloc(pool, 2, 1024);
    if (!a || !b || !guard) return 0;
    guard[0] = 0x55;
    if (!heap_free(pool, 1, a) || heap_alloc(pool, 1, 1800)) return 0;
    if (!heap_free(pool, 1, b) || heap_space(pool).largest != 2064) return 0;
    volatile uint8_t *large = heap_alloc(pool, 1, 1800);
    if (!large) return 0;
    large[1799] = 0x33;
    if (heap_release(pool, 1) != 1800 || guard[0] != 0x55) return 0;
    return heap_release(pool, 2) == 1024 && !pool->owners[1].bytes &&
           !pool->owners[2].bytes && heap_space(pool).largest == 4080;
}

int heap_probe(const struct early_console *early, struct heap *pool)
{
    unsigned cycles = 0;
    while (cycles < 10 && cycle(pool)) ++cycles;
    early->memory(cycles, pool->owners[1].peak, pool->owners[1].bytes, heap_space(pool).largest);
    return cycles == 10;
}
