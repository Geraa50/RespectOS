#pragma once
#include "flash.h"
#include "store.h"

/*
 * The caller must exclusively reserve the first 32768 region bytes for banks:
 * CALC at 0/8192, SNAKE at 16384/24576. Provisioning/formatting is external.
 * An entirely erased pair can be initialized; two damaged banks cannot.
 * Payloads are 0..4096 bytes. Calls share scratch storage: serialize them.
 * Return 1 on success, 0 on failure. A failed save may already be committed
 * if the final readback failed. Failed loads leave out and length unchanged.
 */
int banks_save(const struct flash *, enum store_slot, const void *, size_t);
int banks_load(const struct flash *, enum store_slot, void *, size_t, size_t *);
