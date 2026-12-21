#include <stdio.h>
#include <stdlib.h>

#include "filesystem/flash.h"
#include "filesystem/layout.h"

enum operation { READ = 1, WRITE = 2, ERASE = 4, ALL = READ | WRITE | ERASE };

struct spy {
    unsigned calls;
    enum operation op;
    uint32_t address;
    size_t size;
    const void *buffer;
};

static int record(void *context, enum operation op, uint32_t address,
                  size_t size, const void *buffer)
{
    struct spy *spy = context;
    ++spy->calls;
    spy->op = op;
    spy->address = address;
    spy->size = size;
    spy->buffer = buffer;
    return 1;
}

static int spy_read(void *context, uint32_t address, void *out, size_t size)
{
    return record(context, READ, address, size, out);
}

static int spy_write(void *context, uint32_t address, const void *data, size_t size)
{
    return record(context, WRITE, address, size, data);
}

static int spy_erase(void *context, uint32_t address, size_t size)
{
    return record(context, ERASE, address, size, NULL);
}

static const struct flash_ops ops = {spy_read, spy_write, spy_erase};

struct test_case {
    const char *name;
    struct flash_region region;
    uint32_t offset;
    size_t size;
    unsigned operations;
    unsigned allowed;
    uint32_t address;
};

static int check(const struct test_case *test, enum operation op)
{
    struct spy spy = {0};
    const struct flash flash = {&ops, &spy, test->region};
    unsigned char buffer[FLASH_SECTOR_BYTES] = {0};
    int result;

    switch (op) {
    case READ:
        result = flash_read(&flash, test->offset, buffer, test->size);
        break;
    case WRITE:
        result = flash_write(&flash, test->offset, buffer, test->size);
        break;
    case ERASE:
        result = flash_erase(&flash, test->offset, test->size);
        break;
    default:
        return 0;
    }

    if (test->allowed & op) {
        if (result == 1 && spy.calls == 1 && spy.op == op &&
            spy.address == test->address && spy.size == test->size &&
            spy.buffer == (op == ERASE ? NULL : buffer))
            return 1;
    } else if (result == 0 && spy.calls == 0) {
        return 1;
    }

    fprintf(stderr, "%s: %s: unexpected result or callback\n", test->name,
            op == READ ? "read" : op == WRITE ? "write" : "erase");
    return 0;
}

int main(void)
{
    static const struct test_case cases[] = {
        {"boot last sector", {BOOT_OFFSET, BOOT_LIMIT - BOOT_OFFSET, FLASH_SECTOR_BYTES},
         BOOT_LIMIT - BOOT_OFFSET - FLASH_SECTOR_BYTES, FLASH_SECTOR_BYTES,
         ALL, READ, BOOT_LIMIT - FLASH_SECTOR_BYTES},
        {"cross boot/store", {BOOT_OFFSET, FLASH_BYTES, FLASH_SECTOR_BYTES},
         STORE_OFFSET - 1, 2, READ | WRITE, READ, STORE_OFFSET - 1},
        {"first STORE sector", {STORE_OFFSET, STORE_BYTES, FLASH_SECTOR_BYTES},
         0, FLASH_SECTOR_BYTES, ALL, ALL, STORE_OFFSET},
        {"last STORE sector", {STORE_OFFSET, STORE_BYTES, FLASH_SECTOR_BYTES},
         STORE_BYTES - FLASH_SECTOR_BYTES, FLASH_SECTOR_BYTES,
         ALL, ALL, FLASH_BYTES - FLASH_SECTOR_BYTES},
        {"last flash byte", {STORE_OFFSET, STORE_BYTES, FLASH_SECTOR_BYTES},
         STORE_BYTES - 1, 1, READ | WRITE, READ | WRITE, FLASH_BYTES - 1},
        {"cross flash end", {STORE_OFFSET, STORE_BYTES, FLASH_SECTOR_BYTES},
         STORE_BYTES - 1, 2, READ | WRITE, 0, 0},
        {"past last STORE sector", {STORE_OFFSET, STORE_BYTES, FLASH_SECTOR_BYTES},
         STORE_BYTES, FLASH_SECTOR_BYTES, ALL, 0, 0},
        {"region beyond flash", {FLASH_BYTES, FLASH_SECTOR_BYTES, FLASH_SECTOR_BYTES},
         0, FLASH_SECTOR_BYTES, ALL, 0, 0},
        {"region crosses flash end",
         {FLASH_BYTES - FLASH_SECTOR_BYTES, 2 * FLASH_SECTOR_BYTES, FLASH_SECTOR_BYTES},
         0, FLASH_SECTOR_BYTES, ALL, 0, 0},
        {"physical address wrap",
         {UINT32_MAX - FLASH_SECTOR_BYTES + 1, 2 * FLASH_SECTOR_BYTES, FLASH_SECTOR_BYTES},
         FLASH_SECTOR_BYTES, FLASH_SECTOR_BYTES, ALL, 0, 0},
        {"relative offset overflow", {STORE_OFFSET, STORE_BYTES, FLASH_SECTOR_BYTES},
         UINT32_MAX, 2, READ | WRITE, 0, 0},
        {"length overflow", {STORE_OFFSET, STORE_BYTES, FLASH_SECTOR_BYTES},
         FLASH_SECTOR_BYTES, SIZE_MAX - FLASH_SECTOR_BYTES + 1, ALL, 0, 0},
        {"zero erase size", {STORE_OFFSET, STORE_BYTES, 0},
         0, FLASH_SECTOR_BYTES, ERASE, 0, 0},
        {"unaligned physical address", {STORE_OFFSET + 1, STORE_BYTES - 1, FLASH_SECTOR_BYTES},
         0, FLASH_SECTOR_BYTES, ERASE, 0, 0},
        {"aligned physical address", {STORE_OFFSET + 1, STORE_BYTES - 1, FLASH_SECTOR_BYTES},
         FLASH_SECTOR_BYTES - 1, FLASH_SECTOR_BYTES,
         ALL, ALL, STORE_OFFSET + FLASH_SECTOR_BYTES},
        {"unaligned erase length", {STORE_OFFSET, STORE_BYTES, FLASH_SECTOR_BYTES},
         0, FLASH_SECTOR_BYTES - 1, ERASE, 0, 0},
    };
    static const enum operation operations[] = {READ, WRITE, ERASE};
    int ok = 1;

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
        for (size_t j = 0; j < sizeof operations / sizeof operations[0]; ++j)
            if (cases[i].operations & operations[j])
                ok &= check(&cases[i], operations[j]);

    if (!ok)
        return EXIT_FAILURE;

    puts("flash bounds: OK");
    return EXIT_SUCCESS;
}
