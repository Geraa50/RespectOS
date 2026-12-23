#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "filesystem/banks.h"
#include "filesystem/layout.h"

enum {
    BANK_BYTES = 8192,
    BANK_AREA_BYTES = 4 * BANK_BYTES,
    MAX_PAYLOAD = 4096,
    TRACE_LIMIT = 16
};

struct nor {
    uint8_t bytes[BANK_AREA_BYTES];
    size_t reads;
    size_t writes;
    size_t erases;
    uint32_t write_offset[TRACE_LIMIT];
    size_t write_size[TRACE_LIMIT];
    uint32_t erase_offset[TRACE_LIMIT];
    size_t erase_size[TRACE_LIMIT];
    size_t fail_read_call;
    size_t fail_write_call;
    size_t fail_write_bytes;
    size_t fail_erase_call;
    size_t fail_erase_sectors;
    int fail_next_read;
    int fail_after_body;
    int fail_after_magic;
    int fail_after_magic_bit;
};

static void check_range(uint32_t offset, size_t size)
{
    assert(offset >= STORE_OFFSET);
    assert(offset - STORE_OFFSET <= BANK_AREA_BYTES);
    assert(size <= BANK_AREA_BYTES - (offset - STORE_OFFSET));
}

static int nor_read(void *context, uint32_t offset, void *out, size_t size)
{
    struct nor *nor = context;
    check_range(offset, size);
    ++nor->reads;
    if (nor->fail_next_read || nor->fail_read_call == nor->reads) {
        nor->fail_next_read = 0;
        return 0;
    }
    memcpy(out, nor->bytes + offset - STORE_OFFSET, size);
    return 1;
}

static int nor_write(void *context, uint32_t offset, const void *data,
                     size_t size)
{
    struct nor *nor = context;
    const uint8_t *source = data;
    size_t count = size;
    int fail;

    check_range(offset, size);
    assert(offset % 4 == 0);
    assert(size % 4 == 0);
    ++nor->writes;
    assert(nor->writes <= TRACE_LIMIT);
    nor->write_offset[nor->writes - 1] = offset;
    nor->write_size[nor->writes - 1] = size;
    if (nor->fail_after_magic_bit && size == 4 &&
        offset % BANK_BYTES == 0) {
        for (size_t i = 0; i < size; ++i) {
            uint8_t *destination = &nor->bytes[offset - STORE_OFFSET + i];
            uint8_t bit;

            assert(source[i] == 0);
            if (!*destination) continue;
            bit = *destination & (uint8_t)(0u - *destination);
            *destination &= (uint8_t)~bit;
            nor->fail_after_magic_bit = 0;
            return 0;
        }
        assert(0);
        return 0;
    }
    fail = nor->fail_write_call == nor->writes;
    if (fail && count > nor->fail_write_bytes)
        count = nor->fail_write_bytes;
    assert(count <= size);

    for (size_t i = 0; i < count; ++i) {
        uint8_t *destination = &nor->bytes[offset - STORE_OFFSET + i];
        if ((*destination & source[i]) != source[i]) return 0;
        *destination &= source[i];
    }

    if (nor->fail_after_body && offset % BANK_BYTES == 4 && size > 4) {
        nor->fail_after_body = 0;
        nor->fail_next_read = 1;
    }
    if (nor->fail_after_magic && size == 4 && offset % BANK_BYTES == 0) {
        nor->fail_after_magic = 0;
        nor->fail_next_read = 1;
    }
    return !fail;
}

static int nor_erase(void *context, uint32_t offset, size_t size)
{
    struct nor *nor = context;
    size_t sectors;

    check_range(offset, size);
    assert(offset % FLASH_SECTOR_BYTES == 0);
    assert(size && size % FLASH_SECTOR_BYTES == 0);
    ++nor->erases;
    assert(nor->erases <= TRACE_LIMIT);
    nor->erase_offset[nor->erases - 1] = offset;
    nor->erase_size[nor->erases - 1] = size;
    sectors = size / FLASH_SECTOR_BYTES;
    if (nor->fail_erase_call == nor->erases &&
        sectors > nor->fail_erase_sectors)
        sectors = nor->fail_erase_sectors;
    memset(nor->bytes + offset - STORE_OFFSET, 0xff,
           sectors * FLASH_SECTOR_BYTES);
    return nor->fail_erase_call != nor->erases;
}

static const struct flash_ops nor_ops = {
    nor_read, nor_write, nor_erase
};

static void nor_init(struct nor *nor)
{
    memset(nor, 0, sizeof *nor);
    memset(nor->bytes, 0xff, sizeof nor->bytes);
}

static void power_cycle(struct nor *nor)
{
    memset(&nor->reads, 0,
           sizeof *nor - offsetof(struct nor, reads));
}

static struct flash make_flash(struct nor *nor)
{
    struct flash flash = {
        &nor_ops, nor, { STORE_OFFSET, BANK_AREA_BYTES, FLASH_SECTOR_BYTES }
    };
    return flash;
}

static void expect_load(const struct flash *flash, enum store_slot slot,
                        const void *expected, size_t expected_size)
{
    uint8_t output[MAX_PAYLOAD];
    size_t length = SIZE_MAX;

    assert(expected_size <= sizeof output);
    memset(output, 0xa5, sizeof output);
    assert(banks_load(flash, slot, output, sizeof output, &length));
    assert(length == expected_size);
    assert(!memcmp(output, expected, expected_size));
}

static void expect_previous(const struct flash *flash, enum store_slot slot,
                            const void *expected, size_t expected_size)
{
    uint8_t output[MAX_PAYLOAD];
    size_t length = SIZE_MAX;

    assert(expected_size <= sizeof output);
    memset(output, 0xa5, sizeof output);
    assert(banks_load_previous(flash, slot, output, sizeof output, &length));
    assert(length == expected_size);
    assert(!memcmp(output, expected, expected_size));
}

static void test_previous_requires_pair_and_checks_crc(void)
{
    struct nor nor;
    struct flash flash;
    const char first[] = "previous bank";
    const char second[] = "newest bank";
    uint8_t output[MAX_PAYLOAD];
    uint8_t snapshot[BANK_AREA_BYTES];
    size_t length = SIZE_MAX;
    size_t writes, erases;

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, first, sizeof first));
    memcpy(snapshot, nor.bytes, sizeof snapshot);
    writes = nor.writes;
    erases = nor.erases;
    memset(output, 0xa5, sizeof output);
    assert(!banks_load_previous(&flash, STORE_CALC, output, sizeof output,
                                &length));
    assert(length == SIZE_MAX);
    assert(output[0] == 0xa5);
    assert(!banks_rollback(&flash, STORE_CALC));
    assert(nor.writes == writes && nor.erases == erases);
    assert(!memcmp(snapshot, nor.bytes, sizeof snapshot));
    expect_load(&flash, STORE_CALC, first, sizeof first);

    assert(banks_save(&flash, STORE_CALC, second, sizeof second));
    expect_previous(&flash, STORE_CALC, first, sizeof first);
    expect_load(&flash, STORE_CALC, second, sizeof second);

    /* Damage the old payload: its CRC must reject the previous load. */
    nor.bytes[20] ^= 0x40;
    memset(output, 0x5a, sizeof output);
    length = SIZE_MAX;
    assert(!banks_load_previous(&flash, STORE_CALC, output, sizeof output,
                                &length));
    assert(length == SIZE_MAX);
    assert(output[0] == 0x5a);
    expect_load(&flash, STORE_CALC, second, sizeof second);
}

static void test_rollback_reuses_revoked_bank(void)
{
    struct nor nor;
    struct flash flash;
    const char first[] = "rollback previous";
    const char second[] = "rollback newest";
    const char third[] = "installed after rollback";
    uint8_t snapshot[BANK_AREA_BYTES];
    size_t writes, erases;

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, first, sizeof first));
    assert(banks_save(&flash, STORE_CALC, second, sizeof second));
    memcpy(snapshot, nor.bytes, sizeof snapshot);
    writes = nor.writes;
    erases = nor.erases;

    assert(banks_rollback(&flash, STORE_CALC));
    assert(nor.writes == writes + 1 && nor.erases == erases);
    assert(nor.write_offset[writes] == STORE_OFFSET + BANK_BYTES);
    assert(nor.write_size[writes] == 4);
    assert(!memcmp(snapshot, nor.bytes, BANK_BYTES));
    assert(!memcmp(snapshot + BANK_BYTES + 4, nor.bytes + BANK_BYTES + 4,
                   BANK_BYTES - 4));
    for (size_t i = 0; i < 4; ++i)
        assert(nor.bytes[BANK_BYTES + i] == 0);
    expect_load(&flash, STORE_CALC, first, sizeof first);
    assert(!banks_load_previous(&flash, STORE_CALC, (uint8_t[8]){0}, 8,
                                &(size_t){0}));

    assert(banks_save(&flash, STORE_CALC, third, sizeof third));
    assert(nor.erases == erases + 1);
    expect_load(&flash, STORE_CALC, third, sizeof third);
    expect_previous(&flash, STORE_CALC, first, sizeof first);
}

static void test_rollback_interrupted_write_and_io(void)
{
    struct nor nor;
    struct flash flash;
    const char first[] = "interrupted previous";
    const char second[] = "interrupted newest";
    uint8_t snapshot[BANK_AREA_BYTES];
    uint8_t output[MAX_PAYLOAD];
    size_t length = SIZE_MAX;
    size_t writes, erases;

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, first, sizeof first));
    assert(banks_save(&flash, STORE_CALC, second, sizeof second));
    memcpy(snapshot, nor.bytes, sizeof snapshot);

    /* Neither operation may mutate storage when inspection hits an IO error. */
    for (size_t failed_read = 1; failed_read <= 2; ++failed_read) {
        power_cycle(&nor);
        nor.fail_read_call = failed_read;
        memset(output, 0xa5, sizeof output);
        assert(!banks_load_previous(&flash, STORE_CALC, output, sizeof output,
                                    &length));
        assert(length == SIZE_MAX && output[0] == 0xa5);

        power_cycle(&nor);
        nor.fail_read_call = failed_read;
        writes = nor.writes;
        erases = nor.erases;
        assert(!banks_rollback(&flash, STORE_CALC));
        assert(nor.writes == writes && nor.erases == erases);
        assert(!memcmp(snapshot, nor.bytes, sizeof snapshot));
    }
    power_cycle(&nor);
    expect_load(&flash, STORE_CALC, second, sizeof second);

    /* A torn/failed program that changed nothing leaves rollback retryable. */
    writes = nor.writes;
    erases = nor.erases;
    nor.fail_write_call = writes + 1;
    nor.fail_write_bytes = 0;
    assert(!banks_rollback(&flash, STORE_CALC));
    assert(nor.writes == writes + 1 && nor.erases == erases);
    assert(!memcmp(snapshot, nor.bytes, sizeof snapshot));
    expect_load(&flash, STORE_CALC, second, sizeof second);

    /* Reported failure after all four zero bits landed is still a rollback. */
    nor.fail_write_call = nor.writes + 1;
    nor.fail_write_bytes = 4;
    assert(banks_rollback(&flash, STORE_CALC));
    assert(nor.writes == writes + 2 && nor.erases == erases);
    assert(!memcmp(snapshot, nor.bytes, BANK_BYTES));
    expect_load(&flash, STORE_CALC, first, sizeof first);
}

static void test_rollback_partial_program_recovers(void)
{
    struct nor nor;
    struct flash flash;
    const char first[] = "partial previous";
    const char second[] = "partial newest";
    const char third[] = "installed over partial";
    size_t writes, erases;

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, first, sizeof first));
    assert(banks_save(&flash, STORE_CALC, second, sizeof second));
    writes = nor.writes;
    erases = nor.erases;

    /* Two zero bytes leave a nonzero, but already invalid, newest magic. */
    nor.fail_write_call = writes + 1;
    nor.fail_write_bytes = 2;
    assert(banks_rollback(&flash, STORE_CALC));
    assert(nor.writes == writes + 1 && nor.erases == erases);
    assert(nor.bytes[BANK_BYTES] == 0 && nor.bytes[BANK_BYTES + 1] == 0);
    assert(nor.bytes[BANK_BYTES + 2] != 0 && nor.bytes[BANK_BYTES + 3] != 0);
    expect_load(&flash, STORE_CALC, first, sizeof first);
    assert(!banks_load_previous(&flash, STORE_CALC, (uint8_t[8]){0}, 8,
                                &(size_t){0}));

    assert(banks_save(&flash, STORE_CALC, third, sizeof third));
    assert(nor.erases == erases + 1);
    expect_load(&flash, STORE_CALC, third, sizeof third);
    expect_previous(&flash, STORE_CALC, first, sizeof first);
}

static void test_rollback_minimal_magic_clear(void)
{
    struct nor nor;
    struct flash flash;
    const char first[] = "minimal previous";
    const char second[] = "minimal newest";
    uint8_t previous[BANK_BYTES];
    uint32_t original, current, cleared;
    size_t writes, erases;

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, first, sizeof first));
    assert(banks_save(&flash, STORE_CALC, second, sizeof second));
    memcpy(previous, nor.bytes, sizeof previous);
    memcpy(&original, nor.bytes + BANK_BYTES, sizeof original);
    writes = nor.writes;
    erases = nor.erases;

    /* One cleared original bit is enough for store_mount to reject a bank. */
    nor.fail_after_magic_bit = 1;
    assert(banks_rollback(&flash, STORE_CALC));
    memcpy(&current, nor.bytes + BANK_BYTES, sizeof current);
    cleared = original & ~current;
    assert(current != 0 && current != original);
    assert(cleared && !(cleared & (cleared - 1)));
    assert(nor.writes == writes + 1 && nor.erases == erases);
    assert(!memcmp(previous, nor.bytes, sizeof previous));
    expect_load(&flash, STORE_CALC, first, sizeof first);
}

static void test_rollback_recovers_after_readback_error(void)
{
    struct nor nor;
    struct flash flash;
    const char first[] = "readback previous";
    const char second[] = "readback newest";
    uint8_t snapshot[BANK_AREA_BYTES];
    size_t writes, erases;

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, first, sizeof first));
    assert(banks_save(&flash, STORE_CALC, second, sizeof second));
    memcpy(snapshot, nor.bytes, sizeof snapshot);
    writes = nor.writes;
    erases = nor.erases;

    /* Inspection reads both banks; the third read is the magic readback. */
    nor.fail_read_call = 3;
    assert(banks_rollback(&flash, STORE_CALC));
    assert(nor.writes == writes + 1 && nor.erases == erases);
    assert(!memcmp(snapshot, nor.bytes, BANK_BYTES));
    assert(!memcmp(snapshot + BANK_BYTES + 4, nor.bytes + BANK_BYTES + 4,
                   BANK_BYTES - 4));
    expect_load(&flash, STORE_CALC, first, sizeof first);
    assert(!banks_load_previous(&flash, STORE_CALC, (uint8_t[8]){0}, 8,
                                &(size_t){0}));
}

static void test_rollback_preserves_other_slot(void)
{
    struct nor nor;
    struct flash flash;
    const char calc_old[] = "calc old";
    const char calc_new[] = "calc new";
    const char snake_old[] = "snake old";
    const char snake_new[] = "snake new";
    uint8_t snake_snapshot[2 * BANK_BYTES];
    size_t writes, erases;

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, calc_old, sizeof calc_old));
    assert(banks_save(&flash, STORE_CALC, calc_new, sizeof calc_new));
    assert(banks_save(&flash, STORE_SNAKE, snake_old, sizeof snake_old));
    assert(banks_save(&flash, STORE_SNAKE, snake_new, sizeof snake_new));
    memcpy(snake_snapshot, nor.bytes + 2 * BANK_BYTES,
           sizeof snake_snapshot);
    writes = nor.writes;
    erases = nor.erases;

    assert(banks_rollback(&flash, STORE_CALC));
    assert(nor.writes == writes + 1 && nor.erases == erases);
    assert(!memcmp(snake_snapshot, nor.bytes + 2 * BANK_BYTES,
                   sizeof snake_snapshot));
    expect_load(&flash, STORE_CALC, calc_old, sizeof calc_old);
    expect_load(&flash, STORE_SNAKE, snake_new, sizeof snake_new);
    expect_previous(&flash, STORE_SNAKE, snake_old, sizeof snake_old);
}

static void test_slots_updates_and_magic_order(void)
{
    struct nor nor;
    struct flash flash;
    const char calc1[] = "calc version one";
    const char calc2[] = "calc version two";
    const char calc3[] = "calc version three";
    const char snake[] = "snake stays separate";
    size_t length = 0;

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, calc1, sizeof calc1));
    assert(nor.write_offset[0] == STORE_OFFSET + 4);
    assert(nor.write_offset[1] == STORE_OFFSET);
    assert(nor.write_size[1] == 4);
    assert(banks_save(&flash, STORE_SNAKE, snake, sizeof snake));
    assert(nor.write_offset[2] == STORE_OFFSET + 2 * BANK_BYTES + 4);
    assert(nor.write_offset[3] == STORE_OFFSET + 2 * BANK_BYTES);

    assert(banks_save(&flash, STORE_CALC, calc2, sizeof calc2));
    assert(banks_save(&flash, STORE_CALC, calc3, sizeof calc3));
    assert(nor.erases == 1);
    assert(nor.erase_offset[0] == STORE_OFFSET);
    assert(nor.erase_size[0] == BANK_BYTES);
    expect_load(&flash, STORE_CALC, calc3, sizeof calc3);
    expect_load(&flash, STORE_SNAKE, snake, sizeof snake);
    assert(!banks_load(&flash, STORE_PROBE, (uint8_t[8]){0}, 8, &length));
}

static void test_maximum_payload(void)
{
    struct nor nor;
    struct flash flash;
    uint8_t payload[MAX_PAYLOAD + 1];
    uint8_t output[MAX_PAYLOAD];
    size_t length = 0;
    uint8_t snapshot[BANK_AREA_BYTES];

    nor_init(&nor);
    flash = make_flash(&nor);
    for (size_t i = 0; i < sizeof payload; ++i)
        payload[i] = (uint8_t)(i * 37u + 11u);
    assert(banks_save(&flash, STORE_CALC, payload, MAX_PAYLOAD));
    assert(banks_load(&flash, STORE_CALC, output, sizeof output, &length));
    assert(length == MAX_PAYLOAD);
    assert(!memcmp(payload, output, MAX_PAYLOAD));
    memcpy(snapshot, nor.bytes, sizeof snapshot);
    assert(!banks_save(&flash, STORE_CALC, payload, sizeof payload));
    assert(!memcmp(snapshot, nor.bytes, sizeof snapshot));
    assert(!banks_save(&flash, STORE_CALC, NULL, 1));
    assert(!banks_save(&flash, STORE_SLOT_COUNT, payload, 1));
}

static void test_partial_failures_and_recovery(void)
{
    struct nor nor;
    struct flash flash;
    const char first[] = "confirmed one";
    const char second[] = "confirmed two";
    const char third[] = "candidate three";

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, first, sizeof first));
    assert(banks_save(&flash, STORE_CALC, second, sizeof second));

    nor.fail_write_call = nor.writes + 1;
    nor.fail_write_bytes = 20;
    assert(!banks_save(&flash, STORE_CALC, third, sizeof third));
    power_cycle(&nor);
    expect_load(&flash, STORE_CALC, second, sizeof second);

    nor.fail_erase_call = nor.erases + 1;
    nor.fail_erase_sectors = 1;
    assert(!banks_save(&flash, STORE_CALC, third, sizeof third));
    power_cycle(&nor);
    expect_load(&flash, STORE_CALC, second, sizeof second);

    nor.fail_write_call = nor.writes + 2;
    nor.fail_write_bytes = 0;
    assert(!banks_save(&flash, STORE_CALC, third, sizeof third));
    power_cycle(&nor);
    expect_load(&flash, STORE_CALC, second, sizeof second);

    assert(banks_save(&flash, STORE_CALC, third, sizeof third));
    expect_load(&flash, STORE_CALC, third, sizeof third);
}

static void test_read_errors_block_erase(void)
{
    struct nor nor;
    struct flash flash;
    const char old[] = "active bank";
    const char new_value[] = "next bank";
    uint8_t snapshot[BANK_AREA_BYTES];
    size_t erase_count;

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, old, sizeof old));
    assert(banks_save(&flash, STORE_CALC, new_value, sizeof new_value));
    memcpy(snapshot, nor.bytes, sizeof snapshot);
    erase_count = nor.erases;

    for (size_t failed_read = 1; failed_read <= 2; ++failed_read) {
        power_cycle(&nor);
        nor.fail_read_call = failed_read;
        assert(!banks_save(&flash, STORE_CALC, old, sizeof old));
        assert(nor.erases == erase_count);
        assert(!memcmp(snapshot, nor.bytes, sizeof snapshot));
    }
    power_cycle(&nor);
    expect_load(&flash, STORE_CALC, new_value, sizeof new_value);
}

static void test_readback_failures(void)
{
    struct nor nor;
    struct flash flash;
    const char old[] = "verified old";
    const char new_value[] = "verified new";

    nor_init(&nor);
    flash = make_flash(&nor);
    assert(banks_save(&flash, STORE_CALC, old, sizeof old));
    assert(banks_save(&flash, STORE_CALC, new_value, sizeof new_value));

    nor.fail_after_body = 1;
    assert(!banks_save(&flash, STORE_CALC, old, sizeof old));
    power_cycle(&nor);
    expect_load(&flash, STORE_CALC, new_value, sizeof new_value);

    nor.fail_after_magic = 1;
    assert(!banks_save(&flash, STORE_CALC, old, sizeof old));
    power_cycle(&nor);
    expect_load(&flash, STORE_CALC, old, sizeof old);
}

int main(void)
{
    test_previous_requires_pair_and_checks_crc();
    test_rollback_reuses_revoked_bank();
    test_rollback_interrupted_write_and_io();
    test_rollback_partial_program_recovers();
    test_rollback_minimal_magic_clear();
    test_rollback_recovers_after_readback_error();
    test_rollback_preserves_other_slot();
    test_slots_updates_and_magic_order();
    test_maximum_payload();
    test_partial_failures_and_recovery();
    test_read_errors_block_erase();
    test_readback_failures();
    return 0;
}
