#include "heap.h"

_Static_assert(sizeof(heap_cell) == 16, "heap cell layout");

int heap_init(struct heap *h, heap_cell *cells, size_t count)
{
    if (!cells || count < 2 || count > UINT32_MAX / sizeof *cells) return 0;
    h->cells = cells;
    h->count = count;
    cells->block.span = count;
    cells->block.owner = 0;
    for (unsigned i = 0; i < HEAP_OWNERS; ++i) {
        h->owners[i].bytes = 0;
        h->owners[i].peak = 0;
        h->owners[i].blocks = 0;
    }
    return 1;
}

void *heap_alloc(struct heap *h, unsigned owner, size_t bytes)
{
    if (!owner || owner >= HEAP_OWNERS || !bytes ||
        bytes > (h->count - 1) * sizeof(heap_cell)) return NULL;
    size_t need = 2 + (bytes - 1) / sizeof(heap_cell);
    heap_cell *end = h->cells + h->count;
    for (heap_cell *p = h->cells; p < end; p += p->block.span) {
        if (p->block.owner || p->block.span < need) continue;
        if (p->block.span - need >= 2) {
            p[need].block.span = p->block.span - need;
            p[need].block.owner = 0;
            p->block.span = need;
        }
        p->block.owner = owner;
        p->block.requested = bytes;
        struct usage *u = &h->owners[owner];
        u->bytes += bytes;
        ++u->blocks;
        if (u->bytes > u->peak) u->peak = u->bytes;
        return p + 1;
    }
    return NULL;
}

static size_t reclaim(struct heap *h, unsigned owner, void *target)
{
    if (!owner || owner >= HEAP_OWNERS) return 0;
    size_t released = 0;
    heap_cell *previous = NULL, *end = h->cells + h->count;
    for (heap_cell *p = h->cells; p < end;) {
        heap_cell *next = p + p->block.span;
        if (p->block.owner == owner && (!target || target == p + 1)) {
            h->owners[owner].bytes -= p->block.requested;
            --h->owners[owner].blocks;
            released += p->block.requested;
            p->block.owner = 0;
        }
        if (!p->block.owner && previous && !previous->block.owner)
            previous->block.span += p->block.span;
        else
            previous = p;
        p = next;
    }
    return released;
}

int heap_free(struct heap *h, unsigned owner, void *ptr)
{
    return ptr && reclaim(h, owner, ptr) != 0;
}

size_t heap_release(struct heap *h, unsigned owner)
{
    return reclaim(h, owner, NULL);
}

struct space heap_space(const struct heap *h)
{
    struct space result = {0};
    heap_cell *end = h->cells + h->count;
    for (heap_cell *p = h->cells; p < end; p += p->block.span) {
        if (p->block.owner) continue;
        size_t bytes = (p->block.span - 1) * sizeof *p;
        result.available += bytes;
        if (result.largest < bytes) result.largest = bytes;
    }
    return result;
}
