#include <assert.h>
#include <string.h>
#include "filesystem/flash.h"
#include "filesystem/layout.h"
#include "filesystem/store.h"

static uint8_t flash_memory[STORE_BYTES];
static int read_flash(void *context, uint32_t offset, void *out, size_t size)
{
    (void)context;
    memcpy(out, flash_memory + offset - STORE_OFFSET, size);
    return 1;
}
static int write_flash(void *context, uint32_t offset, const void *data, size_t size)
{
    (void)context;
    memcpy(flash_memory + offset - STORE_OFFSET, data, size);
    return 1;
}
static int erase_flash(void *context, uint32_t offset, size_t size)
{
    (void)context;
    memset(flash_memory + offset - STORE_OFFSET, 0xff, size);
    return 1;
}

static void assert_value(const struct store *store, enum store_slot slot,
                         const char *value)
{
    uint8_t output[32];
    size_t length;
    assert(store_load(store, slot, output, sizeof output, &length));
    assert(length == strlen(value) + 1);
    assert(!memcmp(output, value, length));
}

static void test_interrupted_update(void)
{
    uint8_t area[256], completed[256];
    struct store store, candidate, mounted;
    const char calc_old[] = "calc-old";
    const char snake_old[] = "snake-old";
    const char calc_new[] = "calc-new";
    size_t record_offset, record_size;

    memset(area, 0xff, sizeof area);
    assert(store_mount(&store, area, sizeof area));
    assert(store_commit(&store, STORE_CALC, calc_old, sizeof calc_old));
    assert(store_commit(&store, STORE_SNAKE, snake_old, sizeof snake_old));
    record_offset = store.next;
    memcpy(completed, area, sizeof area);
    assert(store_mount(&candidate, completed, sizeof completed));
    assert(store_commit(&candidate, STORE_CALC, calc_new, sizeof calc_new));
    record_size = candidate.next - record_offset;

    for (size_t payload_bytes = 1; payload_bytes < sizeof calc_new; ++payload_bytes) {
        memcpy(area, completed, sizeof area);
        memset(area + record_offset, 0xff, record_size);
        memcpy(area + record_offset, completed + record_offset,
               16 + payload_bytes);

        uint8_t before[sizeof area];
        memcpy(before, area, sizeof area);
        assert(!store_mount(&mounted, area, sizeof area));
        assert(!memcmp(before, area, sizeof area));
    }

    memcpy(area, completed, sizeof area);
    memset(area + record_offset, 0xff, record_size);
    memcpy(area + record_offset + 16,
           completed + record_offset + 16, record_size - 16);
    {
        uint8_t before[sizeof area];
        memcpy(before, area, sizeof area);
        assert(store_mount(&mounted, area, sizeof area));
        assert_value(&mounted, STORE_CALC, calc_old);
        assert_value(&mounted, STORE_SNAKE, snake_old);
        assert(!store_commit(&mounted, STORE_CALC, calc_new, sizeof calc_new));
        assert(!memcmp(before, area, sizeof area));
    }

    memcpy(area, completed, sizeof area);
    assert(store_mount(&mounted, area, sizeof area));
    assert_value(&mounted, STORE_CALC, calc_new);
    assert_value(&mounted, STORE_SNAKE, snake_old);

    memcpy(area, completed, sizeof area);
    memset(area + record_offset, 0xff, record_size);
    memcpy(area + record_offset + 16,
           completed + record_offset + 16, record_size - 16);
    assert(store_mount(&mounted, area, sizeof area));
    assert_value(&mounted, STORE_CALC, calc_old);
    assert_value(&mounted, STORE_SNAKE, snake_old);

    memcpy(area, completed, sizeof area);
    memset(area + record_offset, 0xff, record_size);
    memcpy(area + record_offset + sizeof(uint32_t),
           completed + record_offset + sizeof(uint32_t),
           record_size - sizeof(uint32_t));
    memset(area + record_offset, 0, sizeof(uint32_t));
    assert(!store_mount(&mounted, area, sizeof area));

    memset(area, 0xff, sizeof area);
    assert(store_mount(&mounted, area, sizeof area));
    assert(store_commit(&mounted, STORE_CALC, calc_new, sizeof calc_new));
    assert_value(&mounted, STORE_CALC, calc_new);
}

int main(void)
{
    uint8_t output[32];
    assert(FLASH_BYTES == 8 * 1024 * 1024);
    assert(STORE_OFFSET == 1024 * 1024);
    assert(STORE_BYTES == 7 * 1024 * 1024);
    const struct flash_ops ops = {read_flash, write_flash, erase_flash};
    const struct flash flash = {&ops, NULL, {STORE_OFFSET, STORE_BYTES, FLASH_SECTOR_BYTES}};
    assert(!flash_read(&flash, STORE_BYTES, output, 1));
    assert(!flash_erase(&flash, 1, FLASH_SECTOR_BYTES));
    uint8_t area[256];
    size_t length;
    struct store store;
    const char first[] = "first";
    const char second[] = "second";

    memset(area, 0xff, sizeof area);
    assert(store_mount(&store, area, sizeof area));
    assert(!store_load(&store, STORE_CALC, output, sizeof output, &length));
    assert(store_commit(&store, STORE_CALC, first, sizeof first));
    assert(store_commit(&store, STORE_CALC, second, sizeof second));
    assert(store_load(&store, STORE_CALC, output, sizeof output, &length));
    assert(length == sizeof second && !memcmp(output, second, length));
    area[16] ^= 1;
    assert(!store_mount(&store, area, sizeof area));

    memset(area, 0xff, sizeof area);
    assert(store_mount(&store, area, sizeof area));
    assert(!store_commit(&store, STORE_CALC, first, 0));
    assert(!store_commit(&store, STORE_SLOT_COUNT, first, sizeof first));
    assert(store_commit(&store, STORE_SNAKE, first, sizeof first));
    assert(store_mount(&store, area, sizeof area));
    assert(store_load(&store, STORE_SNAKE, output, sizeof output, &length));
    assert(length == sizeof first && !memcmp(output, first, length));
    assert(!store_load(&store, STORE_SNAKE, output, sizeof first - 1, &length));
    while (store_commit(&store, STORE_CALC, second, sizeof second)) {}
    assert(store.next <= sizeof area);
    test_interrupted_update();
    return 0;
}
