#include <string.h>
#include "kernel/heap.h"
#include "package.h"

static heap_cell arena[6144];
static struct heap pool;
static unsigned reclaimed;

void vm_init(void)
{
    heap_init(&pool, arena, sizeof arena / sizeof arena[0]);
    reclaimed = 0;
}

unsigned vm_cleanup(void)
{
    unsigned bytes = heap_release(&pool, 1);
    reclaimed += bytes;
    return bytes;
}

struct vm_usage vm_usage(void)
{
    struct space space = heap_space(&pool);
    struct usage owner = pool.owners[1];
    return (struct vm_usage){sizeof arena, owner.bytes, owner.blocks, owner.peak,
                            space.available, space.largest, reclaimed};
}

void *calloc(size_t count, size_t size)
{
    if (!size || count > SIZE_MAX / size) return NULL;
    void *p = heap_alloc(&pool, 1, count * size);
    return p ? memset(p, 0, count * size) : NULL;
}

void free(void *p) { heap_free(&pool, 1, p); }

void *realloc(void *old, size_t size)
{
    if (!size) { free(old); return NULL; }
    void *p = heap_alloc(&pool, 1, size);
    if (p && old) {
        size_t used = ((heap_cell *)old)[-1].block.requested;
        memcpy(p, old, size < used ? size : used);
        free(old);
    }
    return p;
}

void *memset(void *dst, int c, size_t n)
{
    uint8_t *d = dst;
    while (n--) *d++ = c;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    if ((uintptr_t)dst <= (uintptr_t)src) return memcpy(dst, src, n);
    uint8_t *d = dst;
    const uint8_t *s = src;
    while (n) { --n; d[n] = s[n]; }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b;
    for (size_t i = 0; i < n; ++i) if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}

size_t strlen(const char *s)
{
    size_t i = 0;
    while (s[i]) ++i;
    return i;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return (uint8_t)*a - (uint8_t)*b;
}
