#include <assert.h>
#include <string.h>
#include "kernel/heap.h"

int main(void)
{
    heap_cell cells[256];
    struct heap h;
    assert(!heap_init(&h, cells, 1));
    assert(heap_init(&h, cells, 256));
    assert(!heap_alloc(&h, 0, 4) && !heap_alloc(&h, HEAP_OWNERS, 4));
    assert(!heap_alloc(&h, 1, SIZE_MAX) && !heap_alloc(&h, 1, 0));
    for (unsigned i = 0; i < 10; ++i) {
        uint8_t *a = heap_alloc(&h, 1, 1023);
        void *b = heap_alloc(&h, 1, 1024);
        uint8_t *guard = heap_alloc(&h, 2, 1024);
        assert(a && b && guard && !((uintptr_t)a % 16));
        memset(guard, 0x55, 1024);
        assert(!heap_free(&h, 2, a) && !heap_free(&h, 1, a + 1));
        assert(!heap_free(&h, 1, NULL));
        assert(heap_free(&h, 1, a) && !heap_free(&h, 1, a));
        assert(heap_space(&h).available == 1984 && heap_space(&h).largest == 1024);
        assert(!heap_alloc(&h, 1, 1800));
        assert(heap_free(&h, 1, b));
        assert(heap_space(&h).largest == 2064);
        void *large = heap_alloc(&h, 1, 1800);
        assert(large == a);
        memset(large, 0x33, 1800);
        assert(heap_release(&h, 1) == 1800);
        assert(!h.owners[1].bytes && !h.owners[1].blocks && h.owners[1].peak == 2047);
        for (unsigned j = 0; j < 1024; ++j) assert(guard[j] == 0x55);
        assert(heap_release(&h, 2) == 1024);
        assert(heap_space(&h).largest == 4080);
    }
    assert(heap_alloc(&h, 3, 4064) && !heap_space(&h).available);
    assert(heap_release(&h, 3) == 4064);
    assert(heap_alloc(&h, 3, 4080));
}
