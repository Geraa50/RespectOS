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
 * Previous/rollback operations require two valid banks with distinct
 * generations. Rollback invalidates only the newest bank magic and never
 * erases; readback success means that magic is invalid, even if nonzero.
 * If the readback itself fails, both banks are re-inspected and an already
 * durable invalidation is still reported as success. A later save may reuse
 * that bank.
 */
int banks_save(const struct flash *, enum store_slot, const void *, size_t);
int banks_load(const struct flash *, enum store_slot, void *, size_t, size_t *);
int banks_load_previous(const struct flash *, enum store_slot, void *, size_t,
                        size_t *);
int banks_rollback(const struct flash *, enum store_slot);
