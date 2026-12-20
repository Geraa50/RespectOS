#pragma once
#include <stddef.h>
#include <stdint.h>

enum { HEAP_OWNERS = 8 };

typedef union {
    _Alignas(16) uint8_t bytes[16];
    struct { uint32_t span, requested, owner; } block;
} heap_cell;

struct usage {
    size_t bytes, peak, blocks;
};

struct heap {
    heap_cell *cells;
    size_t count;
    struct usage owners[HEAP_OWNERS];
};

struct space { size_t available, largest; };

/* Serialized callers only. Owner zero denotes free space. */
int heap_init(struct heap *h, heap_cell *cells, size_t count);
void *heap_alloc(struct heap *h, unsigned owner, size_t bytes);
int heap_free(struct heap *h, unsigned owner, void *ptr);
size_t heap_release(struct heap *h, unsigned owner);
struct space heap_space(const struct heap *h);
