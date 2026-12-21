#include <string.h>
#include "store.h"

enum { STORE_MAGIC = 0x53505948u, STORE_HEADER = 16, STORE_ALIGN = 16 };

struct record {
    uint32_t magic;
    uint32_t sequence;
    uint32_t slot_length;
    uint32_t crc;
};

static uint32_t crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = 0xffffffffu;
    while (length--) {
        crc ^= *data++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1));
    }
    return ~crc;
}

static size_t aligned(size_t length)
{
    if (length > SIZE_MAX - (STORE_ALIGN - 1)) return SIZE_MAX;
    return (length + (STORE_ALIGN - 1)) & ~(size_t)(STORE_ALIGN - 1);
}

static int header(const struct record *record, enum store_slot *slot,
                  size_t *length)
{
    unsigned value;
    if (record->magic != STORE_MAGIC) return 0;
    value = record->slot_length;
    *slot = (enum store_slot)(value >> 24);
    *length = value & 0x00ffffffu;
    return *slot < STORE_SLOT_COUNT;
}

int store_mount(struct store *store, void *area, size_t size)
{
    uint8_t *bytes = area;
    if (!store || !area || size < STORE_HEADER || size % STORE_ALIGN) return 0;
    store->area = bytes;
    store->size = size;
    store->next = 0;
    while (size - store->next >= STORE_HEADER) {
        struct record record;
        enum store_slot slot;
        size_t length;
        memcpy(&record, bytes + store->next, sizeof record);
        if (record.magic != STORE_MAGIC)
            return (record.magic & STORE_MAGIC) == STORE_MAGIC;
        if (!header(&record, &slot, &length) || !length ||
            length > size - store->next - STORE_HEADER ||
            aligned(STORE_HEADER + length) > size - store->next ||
            record.crc != crc32(store->area + store->next + STORE_HEADER, length))
            return 0;
        store->next += aligned(STORE_HEADER + length);
    }
    return 1;
}

int store_load(const struct store *store, enum store_slot wanted,
               void *out, size_t capacity, size_t *length)
{
    size_t offset, best = 0;
    uint32_t sequence = 0;
    size_t found = 0;
    if (!store || wanted >= STORE_SLOT_COUNT || !out || !length) return 0;
    for (offset = 0; offset < store->next;) {
        struct record record;
        enum store_slot slot;
        size_t size;
        memcpy(&record, store->area + offset, sizeof record);
        if (!header(&record, &slot, &size)) return 0;
        if (slot == wanted && record.sequence >= sequence) {
            best = offset;
            sequence = record.sequence;
            found = size;
        }
        offset += aligned(STORE_HEADER + size);
    }
    if (!found || found > capacity) return 0;
    memcpy(out, store->area + best + STORE_HEADER, found);
    *length = found;
    return 1;
}

int store_commit(struct store *store, enum store_slot slot,
                 const void *data, size_t length)
{
    struct record record;
    uint32_t sequence = 0;
    size_t offset;
    if (!store || slot >= STORE_SLOT_COUNT || !data || !length ||
        length > 0x00ffffffu || store->next > store->size ||
        aligned(STORE_HEADER + length) > store->size - store->next)
        return 0;
    for (offset = store->next; offset < store->size; ++offset)
        if (store->area[offset] != 0xff) return 0;
    for (offset = 0; offset < store->next;) {
        struct record old;
        size_t old_length;
        enum store_slot old_slot;
        memcpy(&old, store->area + offset, sizeof old);
        if (!header(&old, &old_slot, &old_length)) return 0;
        if (old.sequence >= sequence) {
            if (old.sequence == UINT32_MAX) return 0;
            sequence = old.sequence + 1;
        }
        offset += aligned(STORE_HEADER + old_length);
    }
    record.magic = STORE_MAGIC;
    record.sequence = sequence;
    record.slot_length = ((uint32_t)slot << 24) | (uint32_t)length;
    record.crc = crc32(data, length);
    memset(store->area + store->next, 0xff, STORE_HEADER);
    memcpy(store->area + store->next + STORE_HEADER, data, length);
    memset(store->area + store->next + STORE_HEADER + length, 0xff,
           aligned(STORE_HEADER + length) - STORE_HEADER - length);
    memcpy(store->area + store->next + sizeof record.magic,
           (const uint8_t *)&record + sizeof record.magic,
           sizeof record - sizeof record.magic);
    memcpy(store->area + store->next, &record.magic, sizeof record.magic);
    store->next += aligned(STORE_HEADER + length);
    return 1;
}
