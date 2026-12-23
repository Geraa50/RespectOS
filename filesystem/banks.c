#include <string.h>
#include "banks.h"

enum {
    BANK_SIZE = 8192,
    BANK_REGION_SIZE = 4 * BANK_SIZE,
    HYPE_LIMIT = 4096,
    GENERATION_SIZE = 4,
    RECORD_HEADER = 16,
    RECORD_ALIGN = 16,
    PAYLOAD_LIMIT = GENERATION_SIZE + HYPE_LIMIT,
    RECORD_LIMIT = (RECORD_HEADER + PAYLOAD_LIMIT + RECORD_ALIGN - 1) &
                   ~(RECORD_ALIGN - 1),
    SCRATCH_SIZE = RECORD_LIMIT + PAYLOAD_LIMIT
};

enum bank_state { BANK_IO, BANK_ERASED, BANK_DAMAGED, BANK_VALID };

struct bank_info {
    enum bank_state state;
    uint32_t magic;
    uint32_t generation;
    size_t length;
};

static union {
    uint32_t alignment;
    unsigned char bytes[SCRATCH_SIZE];
} scratch;

_Static_assert(sizeof(uint32_t) == GENERATION_SIZE, "generation size");
_Static_assert(SCRATCH_SIZE >= BANK_SIZE, "bank scratch size");

static int parameters(const struct flash *flash, enum store_slot slot,
                      uint32_t *base)
{
    if (!flash || !flash->ops || !flash->ops->read ||
        (slot != STORE_CALC && slot != STORE_SNAKE) ||
        flash->region.size < BANK_REGION_SIZE ||
        flash->region.offset > UINT32_MAX - flash->region.size)
        return 0;
    *base = slot == STORE_CALC ? 0 : 2 * BANK_SIZE;
    return 1;
}

static int erased(const unsigned char *data, size_t length)
{
    for (size_t i = 0; i < length; ++i)
        if (data[i] != 0xff) return 0;
    return 1;
}

static struct bank_info inspect(const struct flash *flash, uint32_t offset,
                                enum store_slot slot)
{
    struct bank_info info = { BANK_IO, 0, 0, 0 };
    struct store store;
    uint32_t slot_length, sequence;
    size_t payload_length, record_length, loaded;
    unsigned char *bytes = scratch.bytes;

    if (!flash_read(flash, offset, bytes, BANK_SIZE)) return info;
    memcpy(&info.magic, bytes, sizeof info.magic);
    if (erased(bytes, BANK_SIZE)) {
        info.state = BANK_ERASED;
        return info;
    }
    info.state = BANK_DAMAGED;
    if (!store_mount(&store, bytes, BANK_SIZE)) return info;
    memcpy(&sequence, bytes + 4, sizeof sequence);
    memcpy(&slot_length, bytes + 8, sizeof slot_length);
    payload_length = slot_length & 0x00ffffffu;
    if (sequence != 0 || (slot_length >> 24) != (uint32_t)slot ||
        payload_length < GENERATION_SIZE || payload_length > PAYLOAD_LIMIT)
        return info;
    record_length = (RECORD_HEADER + payload_length + RECORD_ALIGN - 1) &
                    ~(size_t)(RECORD_ALIGN - 1);
    if (store.next != record_length ||
        !erased(bytes + RECORD_HEADER + payload_length,
                BANK_SIZE - RECORD_HEADER - payload_length) ||
        !store_load(&store, slot, bytes + RECORD_LIMIT, PAYLOAD_LIMIT, &loaded) ||
        loaded != payload_length)
        return info;
    memcpy(&info.generation, bytes + RECORD_LIMIT, GENERATION_SIZE);
    info.length = loaded - GENERATION_SIZE;
    info.state = BANK_VALID;
    return info;
}

static int newest_bank(const struct bank_info info[2])
{
    if (info[0].state != BANK_VALID || info[1].state != BANK_VALID ||
        info[0].generation == info[1].generation)
        return -1;
    return info[1].generation > info[0].generation ? 1 : 0;
}

static int select_bank(const struct bank_info info[2])
{
    if (info[0].state == BANK_VALID && info[1].state == BANK_VALID) {
        if (info[0].generation == info[1].generation) return -1;
        return info[1].generation > info[0].generation ? 1 : 0;
    }
    if (info[0].state == BANK_VALID) return 0;
    if (info[1].state == BANK_VALID) return 1;
    return -1;
}

/* A NULL expected buffer verifies erased bytes. */
static int verify(const struct flash *flash, uint32_t offset,
                  const unsigned char *expected, size_t length)
{
    uint32_t words[16];
    while (length) {
        size_t count = length < sizeof words ? length : sizeof words;
        if (!flash_read(flash, offset, words, count)) return 0;
        if (expected) {
            if (memcmp(words, expected, count)) return 0;
            expected += count;
        } else if (!erased((const unsigned char *)words, count)) {
            return 0;
        }
        offset += (uint32_t)count;
        length -= count;
    }
    return 1;
}

int banks_save(const struct flash *flash, enum store_slot slot,
               const void *data, size_t length)
{
    struct bank_info info[2];
    struct store store;
    uint32_t base, offset, generation;
    int active, target;
    unsigned char *bytes = scratch.bytes;

    if (!parameters(flash, slot, &base) || (!data && length) ||
        length > HYPE_LIMIT || !flash->ops->write || !flash->ops->erase ||
        !flash->region.erase_size ||
        BANK_SIZE % flash->region.erase_size ||
        flash->region.offset % flash->region.erase_size ||
        flash->region.offset % 4)
        return 0;
    info[0] = inspect(flash, base, slot);
    info[1] = inspect(flash, base + BANK_SIZE, slot);
    if (info[0].state == BANK_IO || info[1].state == BANK_IO) return 0;
    active = select_bank(info);
    if (active < 0) {
        if (info[0].state != BANK_ERASED || info[1].state != BANK_ERASED)
            return 0;
        target = 0;
        generation = 0;
    } else {
        if (info[active].generation == UINT32_MAX) return 0;
        target = 1 - active;
        generation = info[active].generation + 1;
    }
    memset(bytes, 0xff, RECORD_LIMIT);
    memcpy(bytes + RECORD_LIMIT, &generation, GENERATION_SIZE);
    if (length) memcpy(bytes + RECORD_LIMIT + GENERATION_SIZE, data, length);
    if (!store_mount(&store, bytes, RECORD_LIMIT) ||
        !store_commit(&store, slot, bytes + RECORD_LIMIT,
                      GENERATION_SIZE + length))
        return 0;
    offset = base + (uint32_t)target * BANK_SIZE;
    if (info[target].state != BANK_ERASED &&
        !flash_erase(flash, offset, BANK_SIZE))
        return 0;
    if (!verify(flash, offset, NULL, BANK_SIZE) ||
        !flash_write(flash, offset + 4, bytes + 4, store.next - 4) ||
        !verify(flash, offset + 4, bytes + 4, store.next - 4) ||
        !flash_write(flash, offset, bytes, 4))
        return 0;
    return verify(flash, offset, bytes, store.next) &&
           verify(flash, offset + (uint32_t)store.next, NULL,
                  BANK_SIZE - store.next);
}

int banks_load(const struct flash *flash, enum store_slot slot,
               void *out, size_t capacity, size_t *length)
{
    struct bank_info info[2], selected;
    uint32_t base;
    int active;

    if (!parameters(flash, slot, &base) || !length || (!out && capacity))
        return 0;
    info[0] = inspect(flash, base, slot);
    info[1] = inspect(flash, base + BANK_SIZE, slot);
    if (info[0].state == BANK_IO || info[1].state == BANK_IO) return 0;
    active = select_bank(info);
    if (active < 0 || info[active].length > capacity ||
        (!out && info[active].length))
        return 0;
    selected = inspect(flash, base + (uint32_t)active * BANK_SIZE, slot);
    if (selected.state != BANK_VALID ||
        selected.generation != info[active].generation ||
        selected.length != info[active].length)
        return 0;
    if (selected.length)
        memcpy(out, scratch.bytes + RECORD_LIMIT + GENERATION_SIZE,
               selected.length);
    *length = selected.length;
    return 1;
}

int banks_load_previous(const struct flash *flash, enum store_slot slot,
                        void *out, size_t capacity, size_t *length)
{
    struct bank_info info[2], selected;
    uint32_t base;
    int newest, previous;

    if (!parameters(flash, slot, &base) || !length || (!out && capacity))
        return 0;
    info[0] = inspect(flash, base, slot);
    info[1] = inspect(flash, base + BANK_SIZE, slot);
    if (info[0].state == BANK_IO || info[1].state == BANK_IO) return 0;
    newest = newest_bank(info);
    if (newest < 0)
        return 0;
    previous = 1 - newest;
    if (info[previous].length > capacity ||
        (!out && info[previous].length))
        return 0;
    selected = inspect(flash, base + (uint32_t)previous * BANK_SIZE, slot);
    if (selected.state != BANK_VALID ||
        selected.generation != info[previous].generation ||
        selected.length != info[previous].length)
        return 0;
    if (selected.length)
        memcpy(out, scratch.bytes + RECORD_LIMIT + GENERATION_SIZE,
               selected.length);
    *length = selected.length;
    return 1;
}

int banks_rollback(const struct flash *flash, enum store_slot slot)
{
    static const uint32_t revoked = 0;
    struct bank_info info[2];
    uint32_t base, magic, original;
    int newest;

    if (!parameters(flash, slot, &base) || !flash->ops->write ||
        flash->region.offset % 4)
        return 0;
    info[0] = inspect(flash, base, slot);
    info[1] = inspect(flash, base + BANK_SIZE, slot);
    if (info[0].state == BANK_IO || info[1].state == BANK_IO) return 0;
    newest = newest_bank(info);
    if (newest < 0) return 0;
    original = info[newest].magic;

    /* A reported write error is inconclusive on NOR: decide by readback. */
    (void)flash_write(flash, base + (uint32_t)newest * BANK_SIZE,
                      &revoked, sizeof revoked);
    if (!flash_read(flash, base + (uint32_t)newest * BANK_SIZE,
                    &magic, sizeof magic)) {
        /*
         * The invalidation may already be durable even when the readback
         * failed. Re-inspect both banks so callers do not reject a rollback
         * that removed the newest generation from persistent storage.
         */
        info[0] = inspect(flash, base, slot);
        info[1] = inspect(flash, base + BANK_SIZE, slot);
        if (info[0].state == BANK_IO || info[1].state == BANK_IO) return 0;
        return (info[0].state == BANK_VALID) != (info[1].state == BANK_VALID) &&
               (info[0].state == BANK_DAMAGED ||
                info[1].state == BANK_DAMAGED);
    }
    /* store_mount rejects a changed magic once an original bit is missing. */
    return magic != original && (magic & original) != original;
}
