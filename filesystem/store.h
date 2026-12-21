#pragma once
#include <stddef.h>
#include <stdint.h>

enum store_slot { STORE_PROBE, STORE_CALC, STORE_SNAKE, STORE_SLOT_COUNT };

struct store {
    uint8_t *area;
    size_t size;
    size_t next;
};

int store_mount(struct store *store, void *area, size_t size);
int store_load(const struct store *store, enum store_slot slot,
               void *out, size_t capacity, size_t *length);
int store_commit(struct store *store, enum store_slot slot,
                 const void *data, size_t length);
