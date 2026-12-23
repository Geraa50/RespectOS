#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define RESPECT_STORAGE_HOST_TEST
#define RESPECT_STORAGE_OFFSET 0x00538000u
#define RESPECT_SPI_TRANSACTION_TIMEOUT 32u
#define RESPECT_SPI_FLASH_TIMEOUT 64u

enum {
    EMU_FLASH_BYTES = 0x800000,
    EMU_STORAGE_BYTES = 0x8000,
    EMU_SECTOR_BYTES = 0x1000,
    EMU_PAGE_BYTES = 0x100,
    EMU_CMD = 0x00,
    EMU_ADDR = 0x04,
    EMU_CTRL = 0x08,
    EMU_USER = 0x18,
    EMU_USER1 = 0x1c,
    EMU_USER2 = 0x20,
    EMU_MOSI_DLEN = 0x24,
    EMU_MISO_DLEN = 0x28,
    EMU_RD_STATUS = 0x2c,
    EMU_CACHE_FCTRL = 0x3c,
    EMU_FSM = 0x54,
    EMU_W0 = 0x58,
    EMU_REG_BYTES = 0x100,
    EMU_FLASH_PE = 1u << 17,
    EMU_USR = 1u << 18,
    EMU_USR_COMMAND = 1u << 31,
    EMU_USR_ADDR = 1u << 30,
    EMU_USR_MISO = 1u << 28,
    EMU_WREN = 1u << 30,
    EMU_RDSR = 1u << 27,
    EMU_PP = 1u << 25,
    EMU_SE = 1u << 24,
    EMU_CACHE_USR_CMD_4BYTE = 1u << 1,
    EMU_STATUS_WIP = 1u,
    EMU_STATUS_WEL = 2u
};

static uint32_t registers[EMU_REG_BYTES / sizeof(uint32_t)];
static uint8_t nor[EMU_FLASH_BYTES];
static uint32_t status;
static unsigned busy_polls;
static unsigned commands;
static unsigned programs;
static uint32_t stuck_command;
static size_t longest_program;

static uint32_t *emu_reg(unsigned offset)
{
    assert(offset < EMU_REG_BYTES && offset % sizeof(uint32_t) == 0);
    return &registers[offset / sizeof(uint32_t)];
}

static void emu_read_command(void)
{
    uint32_t user = *emu_reg(EMU_USER);
    uint32_t command = *emu_reg(EMU_USER2) & 0xffffu;
    uint32_t address = *emu_reg(EMU_ADDR);
    size_t count = ((*emu_reg(EMU_MISO_DLEN) & 0x3ffu) + 1u) / 8u;

    assert(user == (EMU_USR_COMMAND | EMU_USR_ADDR | EMU_USR_MISO));
    assert(command == 0x03u && count && count <= 64u);
    for (size_t byte = 0; byte < count; ++byte) {
        uint32_t *word = emu_reg(EMU_W0 + (uint32_t)(byte & ~3u));
        uint32_t shift = (uint32_t)(byte & 3u) * 8u;

        *word = (*word & ~(0xffu << shift)) |
                ((uint32_t)nor[address + byte] << shift);
    }
}

static void emu_program(uint32_t address_length)
{
    uint32_t address = address_length & 0x00ffffffu;
    size_t count = address_length >> 24;

    assert(address % EMU_PAGE_BYTES + count <= EMU_PAGE_BYTES);
    assert(count && count <= 64u);
    assert(!(*emu_reg(EMU_CACHE_FCTRL) & EMU_CACHE_USR_CMD_4BYTE));
    if (!(status & EMU_STATUS_WEL))
        return;
    for (size_t byte = 0; byte < count; ++byte) {
        uint32_t word = *emu_reg(EMU_W0 + (uint32_t)(byte & ~3u));
        nor[address + byte] &= (uint8_t)(word >> ((byte & 3u) * 8u));
    }
    ++programs;
    if (count > longest_program)
        longest_program = count;
    status &= ~EMU_STATUS_WEL;
    busy_polls = 1;
}

static void emu_erase(uint32_t address_length)
{
    uint32_t address = address_length & 0x00ffffffu;

    assert(address_length == address);
    assert(address % EMU_SECTOR_BYTES == 0);
    assert(!(*emu_reg(EMU_CACHE_FCTRL) & EMU_CACHE_USR_CMD_4BYTE));
    if (!(status & EMU_STATUS_WEL))
        return;
    memset(nor + address, 0xff, EMU_SECTOR_BYTES);
    status &= ~EMU_STATUS_WEL;
    busy_polls = 1;
}

static void emu_command(uint32_t command)
{
    ++commands;
    if (command & EMU_USR)
        emu_read_command();
    if (command & EMU_WREN)
        status |= EMU_STATUS_WEL;
    if (command & EMU_PP)
        emu_program(*emu_reg(EMU_ADDR));
    if (command & EMU_SE)
        emu_erase(*emu_reg(EMU_ADDR));
    if (command & EMU_RDSR) {
        if (busy_polls) {
            --busy_polls;
            status |= EMU_STATUS_WIP;
        } else {
            status &= ~EMU_STATUS_WIP;
        }
        *emu_reg(EMU_RD_STATUS) = status;
    }
    *emu_reg(EMU_CMD) = 0;
    *emu_reg(EMU_FSM) = 0;
}

uint32_t storage_spi_read(unsigned offset)
{
    return *emu_reg(offset);
}

void storage_spi_write(unsigned offset, uint32_t value)
{
    *emu_reg(offset) = value;
    if (offset == EMU_CMD && value && !(value & stuck_command))
        emu_command(value);
}

#include "../arch/xtensa/storage.c"

/* Official ESP32-S3 SPI_MEM1 definitions used by the optional write path. */
_Static_assert(SPI_CMD_OFFSET == EMU_CMD, "SPI_MEM_CMD_REG offset");
_Static_assert(SPI_ADDR_OFFSET == EMU_ADDR, "SPI_MEM_ADDR_REG offset");
_Static_assert(SPI_CACHE_FCTRL_OFFSET == EMU_CACHE_FCTRL,
               "SPI_MEM_CACHE_FCTRL_REG offset");
_Static_assert(SPI_FLASH_PP == EMU_PP, "SPI_MEM_FLASH_PP bit");
_Static_assert(SPI_FLASH_SE == EMU_SE, "SPI_MEM_FLASH_SE bit");
_Static_assert(SPI_FLASH_WREN == EMU_WREN, "SPI_MEM_FLASH_WREN bit");
_Static_assert(SPI_FLASH_RDSR == EMU_RDSR, "SPI_MEM_FLASH_RDSR bit");
_Static_assert(SPI_CACHE_USR_CMD_4BYTE == EMU_CACHE_USR_CMD_4BYTE,
               "SPI_MEM_CACHE_USR_CMD_4BYTE bit");

#ifdef RESPECT_STORAGE_WRITE
static int erased(uint32_t offset, size_t size)
{
    for (size_t byte = 0; byte < size; ++byte)
        if (nor[offset + byte] != 0xff)
            return 0;
    return 1;
}
#endif

static void seed_registers(void)
{
    static const uint32_t seeded[] = {
        EMU_CTRL, EMU_ADDR, EMU_USER, EMU_USER1, EMU_USER2,
        EMU_MISO_DLEN, EMU_MOSI_DLEN, EMU_CACHE_FCTRL
    };

    memset(registers, 0, sizeof registers);
    for (unsigned word = 0; word < sizeof seeded / sizeof seeded[0]; ++word)
        *emu_reg(seeded[word]) = 0x1000u + word;
    for (unsigned word = 0; word < 16u; ++word)
        *emu_reg(EMU_W0 + word * 4u) = 0xa5000000u + word;
}

static void assert_read_registers_restored(void)
{
    static const uint32_t seeded[] = {
        EMU_CTRL, EMU_ADDR, EMU_USER, EMU_USER1, EMU_USER2, EMU_MISO_DLEN
    };

    for (unsigned word = 0; word < sizeof seeded / sizeof seeded[0]; ++word)
        assert(*emu_reg(seeded[word]) == 0x1000u + word);
    assert(*emu_reg(EMU_CMD) == 0 && *emu_reg(EMU_FSM) == 0);
}

#ifdef RESPECT_STORAGE_WRITE
static void assert_write_registers_restored(void)
{
    static const uint32_t seeded[] = {
        EMU_CTRL, EMU_ADDR, EMU_USER, EMU_USER1, EMU_USER2,
        EMU_MISO_DLEN, EMU_MOSI_DLEN, EMU_CACHE_FCTRL
    };

    for (unsigned word = 0; word < sizeof seeded / sizeof seeded[0]; ++word)
        assert(*emu_reg(seeded[word]) == 0x1000u + word);
    for (unsigned word = 0; word < 16u; ++word)
        assert(*emu_reg(EMU_W0 + word * 4u) == 0xa5000000u + word);
    assert(*emu_reg(EMU_CMD) == 0 && *emu_reg(EMU_FSM) == 0);
}
#endif

static void test_read_path(const struct flash *storage)
{
    uint8_t expected[300];
    uint8_t readback[sizeof expected];

    for (unsigned byte = 0; byte < sizeof expected; ++byte)
        expected[byte] = (uint8_t)(byte * 11u + 5u);
    memcpy(nor + RESPECT_STORAGE_OFFSET + 17u, expected, sizeof expected);
    seed_registers();
    commands = 0;

    /* FLASH_PE is not READ/USR and must not disable the validated read path. */
    *emu_reg(EMU_CMD) = EMU_FLASH_PE;
    assert(storage->ops->read(NULL, RESPECT_STORAGE_OFFSET + 17u,
                              readback, sizeof readback));
    assert(commands == 5u);
    assert(!memcmp(expected, readback, sizeof expected));
    assert_read_registers_restored();

    assert(storage->ops->read(NULL, RESPECT_STORAGE_OFFSET, NULL, 0));
    assert(!storage->ops->read(NULL, RESPECT_STORAGE_OFFSET - 1u,
                               readback, sizeof readback));
    assert(!storage->ops->read(NULL, RESPECT_STORAGE_OFFSET + EMU_STORAGE_BYTES,
                               readback, 1));
    assert(!storage->ops->read(NULL, RESPECT_STORAGE_OFFSET, NULL, 1));
}

int main(void)
{
    const struct flash *storage = board_storage();
    const uint32_t base = RESPECT_STORAGE_OFFSET;

    memset(nor, 0xff, sizeof nor);
    assert(storage && storage->ops && storage->ops->read);
    assert(storage->region.offset == base &&
           storage->region.size == EMU_STORAGE_BYTES &&
           storage->region.erase_size == EMU_SECTOR_BYTES);
    test_read_path(storage);

#ifndef RESPECT_STORAGE_WRITE
    /* The default driver is deliberately read-only. */
    assert(!storage->ops->write && !storage->ops->erase);
    return 0;
#else
    uint8_t source[300];
    uint8_t readback[sizeof source];
    unsigned rejected;

    assert(storage->ops->write && storage->ops->erase);
    memset(nor + base - EMU_SECTOR_BYTES, 0x5a, EMU_SECTOR_BYTES);
    memset(nor + base, 0xa5, EMU_SECTOR_BYTES);
    memset(nor + base + EMU_SECTOR_BYTES, 0x3c, EMU_SECTOR_BYTES);
    seed_registers();
    commands = 0;

    /* The physical window is the only writable and erasable area. */
    assert(!storage->ops->write(NULL, base - 1u, source, 1));
    assert(!storage->ops->write(NULL, base + EMU_STORAGE_BYTES, source, 1));
    assert(!storage->ops->write(NULL, base + EMU_STORAGE_BYTES - 1u, source, 2));
    assert(!storage->ops->write(NULL, base, NULL, 1));
    assert(!storage->ops->erase(NULL, base + 1u, EMU_SECTOR_BYTES));
    assert(!storage->ops->erase(NULL, base, EMU_SECTOR_BYTES + 1u));
    assert(!storage->ops->erase(NULL, base - EMU_SECTOR_BYTES, EMU_SECTOR_BYTES));
    assert(!storage->ops->erase(NULL, base + EMU_STORAGE_BYTES, EMU_SECTOR_BYTES));
    rejected = commands;
    assert(!rejected);
    for (size_t byte = 0; byte < EMU_SECTOR_BYTES; ++byte)
        assert(nor[base - EMU_SECTOR_BYTES + byte] == 0x5a);

    assert(storage->ops->erase(NULL, base, EMU_SECTOR_BYTES));
    assert(erased(base, EMU_SECTOR_BYTES));
    assert(nor[base - 1u] == 0x5a);
    assert(nor[base + EMU_SECTOR_BYTES] == 0x3c);
    assert_write_registers_restored();

    /* A program splits at both the 64-byte FIFO and 256-byte page. */
    for (unsigned byte = 0; byte < sizeof source; ++byte)
        source[byte] = (uint8_t)(byte * 7u + 3u);
    programs = 0;
    longest_program = 0;
    assert(storage->ops->write(NULL, base + 250u, source, sizeof source));
    assert(programs == 6u && longest_program == 64u);
    assert_write_registers_restored();
    assert(storage->ops->read(NULL, base + 250u, readback, sizeof readback));
    assert(!memcmp(source, readback, sizeof source));
    assert(erased(base, 250u));
    assert(erased(base + 250u + sizeof source,
                  EMU_SECTOR_BYTES - 250u - sizeof source));
    assert_read_registers_restored();

    /* A controller timeout never executes a later command or unlocks SPI1. */
    stuck_command = EMU_SE;
    commands = 0;
    assert(!storage->ops->erase(NULL, base + 2u * EMU_SECTOR_BYTES,
                                EMU_SECTOR_BYTES));
    assert(commands == 3u);
    assert(nor[base + 2u * EMU_SECTOR_BYTES] == 0xff);
    assert(!storage->ops->read(NULL, base, readback, 1));
    return 0;
#endif
}
