#include <stddef.h>
#include <stdint.h>

#include "filesystem/flash.h"
#include "filesystem/layout.h"
#include "hal/storage.h"

#ifndef RESPECT_STORAGE_OFFSET
#define RESPECT_STORAGE_OFFSET 0x00100000u
#endif

#define STORAGE_BYTES 0x8000u
#define FLASH_BYTES 0x800000u
#define SPI1_BASE 0x60002000u
#define SPI_REG(offset) (SPI1_BASE + (offset))

/* ESP32-S3 SPI_MEM1 register map. */
#define SPI_CMD_OFFSET 0x00u
#define SPI_ADDR_OFFSET 0x04u
#define SPI_CTRL_OFFSET 0x08u
#define SPI_USER_OFFSET 0x18u
#define SPI_USER1_OFFSET 0x1cu
#define SPI_USER2_OFFSET 0x20u
#define SPI_MOSI_DLEN_OFFSET 0x24u
#define SPI_MISO_DLEN_OFFSET 0x28u
#define SPI_RD_STATUS_OFFSET 0x2cu
#define SPI_CACHE_FCTRL_OFFSET 0x3cu
#define SPI_FSM_OFFSET 0x54u
#define SPI_W0_OFFSET 0x58u
#define SPI_BUFFER_WORDS 16u

/* ESP32-S3 SPI_MEM_CMD_REG trigger bits. */
#define SPI_USR (1u << 18)
#define SPI_FLASH_WREN (1u << 30)
#define SPI_FLASH_RDSR (1u << 27)
#define SPI_FLASH_PP (1u << 25)
#define SPI_FLASH_SE (1u << 24)
#define SPI_FSM_BUSY 7u

#define SPI_USR_COMMAND (1u << 31)
#define SPI_USR_ADDR (1u << 30)
#define SPI_USR_DUMMY (1u << 29)
#define SPI_USR_MISO (1u << 28)
#define SPI_USR_MOSI (1u << 27)
#define SPI_READ_PHASES (SPI_USR_COMMAND | SPI_USR_ADDR | SPI_USR_MISO)
#define SPI_USR_COMMAND_BITLEN (0xfu << 28)
#define SPI_USR_COMMAND_VALUE 0xffffu
#define SPI_USR_ADDR_BITLEN (0x3fu << 26)
#define SPI_USR_MISO_DBITLEN 0x3ffu
#define SPI_CACHE_USR_CMD_4BYTE (1u << 1)
#define SPI_MEM_FREAD_DIO (1u << 23)
#define SPI_MEM_FREAD_QUAD (1u << 20)
#define SPI_MEM_FREAD_DUAL (1u << 14)
#define SPI_MEM_FREAD_QIO (1u << 24)

#define SPI_COMMAND_READ 0x03u
#define SPI_STATUS_WIP 0x01u
#define SPI_STATUS_WEL 0x02u
#define SPI_PAGE_BYTES 0x100u
#define SPI_BUFFER_BYTES 64u

#ifdef RESPECT_STORAGE_HOST_TEST
extern uint32_t storage_spi_read(unsigned offset);
extern void storage_spi_write(unsigned offset, uint32_t value);
#define SPI_READ(offset) storage_spi_read(offset)
#define SPI_WRITE(offset, value) storage_spi_write(offset, value)
#define SPI_BARRIER() ((void)0)
#else
#define SPI_READ(offset) (*(volatile uint32_t *)SPI_REG(offset))
#define SPI_WRITE(offset, value) (*(volatile uint32_t *)SPI_REG(offset) = (value))
#define SPI_BARRIER() __asm__ volatile("memw" ::: "memory")
#endif

_Static_assert(RESPECT_STORAGE_OFFSET <= FLASH_BYTES - STORAGE_BYTES,
               "storage exceeds flash");
_Static_assert(RESPECT_STORAGE_OFFSET >= STORE_OFFSET,
               "storage precedes store");
_Static_assert((RESPECT_STORAGE_OFFSET & 0xfffu) == 0,
               "storage is not sector aligned");

#ifdef RESPECT_STORAGE_WRITE
_Static_assert(RESPECT_STORAGE_OFFSET == 0x00538000u,
               "writable storage is restricted to the verified bank window");

#ifndef RESPECT_SPI_TRANSACTION_TIMEOUT
#define RESPECT_SPI_TRANSACTION_TIMEOUT 1000000u
#endif
#ifndef RESPECT_SPI_FLASH_TIMEOUT
#define RESPECT_SPI_FLASH_TIMEOUT 300000000u
#endif

/* Only commands issued by this driver participate in write-side idle checks. */
#define SPI_WRITE_COMMAND_MASK \
    (SPI_USR | SPI_FLASH_WREN | SPI_FLASH_RDSR | SPI_FLASH_PP | SPI_FLASH_SE)

struct spi1_state {
    uint32_t ctrl;
    uint32_t addr;
    uint32_t user;
    uint32_t user1;
    uint32_t user2;
    uint32_t mosi_dlen;
    uint32_t miso_dlen;
    uint32_t cache_fctrl;
    uint32_t buffer[SPI_BUFFER_WORDS];
};

static int spi1_busy;

static uint32_t spi1_mask_interrupts(void)
{
#ifdef RESPECT_STORAGE_HOST_TEST
    return 0;
#else
    uint32_t state;
    __asm__ volatile("rsil %0, 15\n\trsync" : "=a"(state) :: "memory");
    return state;
#endif
}

static void spi1_restore_interrupts(uint32_t state)
{
#ifdef RESPECT_STORAGE_HOST_TEST
    (void)state;
#else
    __asm__ volatile("wsr %0, ps\n\trsync" :: "a"(state) : "memory");
#endif
}

static int spi1_reserve(void)
{
    uint32_t interrupts = spi1_mask_interrupts();
    int reserved = !spi1_busy;

    if (reserved)
        spi1_busy = 1;
    spi1_restore_interrupts(interrupts);
    return reserved;
}

static void spi1_release(void)
{
    uint32_t interrupts = spi1_mask_interrupts();

    spi1_busy = 0;
    spi1_restore_interrupts(interrupts);
}

static int spi1_write_idle(void)
{
    return !(SPI_READ(SPI_CMD_OFFSET) & SPI_WRITE_COMMAND_MASK) &&
           !(SPI_READ(SPI_FSM_OFFSET) & SPI_FSM_BUSY);
}

static int spi1_enter(struct spi1_state *state)
{
    if (!spi1_reserve())
        return 0;
    state->ctrl = SPI_READ(SPI_CTRL_OFFSET);
    state->addr = SPI_READ(SPI_ADDR_OFFSET);
    state->user = SPI_READ(SPI_USER_OFFSET);
    state->user1 = SPI_READ(SPI_USER1_OFFSET);
    state->user2 = SPI_READ(SPI_USER2_OFFSET);
    state->mosi_dlen = SPI_READ(SPI_MOSI_DLEN_OFFSET);
    state->miso_dlen = SPI_READ(SPI_MISO_DLEN_OFFSET);
    state->cache_fctrl = SPI_READ(SPI_CACHE_FCTRL_OFFSET);
    for (unsigned word = 0; word < SPI_BUFFER_WORDS; ++word)
        state->buffer[word] = SPI_READ(SPI_W0_OFFSET + word * 4u);
    return 1;
}

/* A timed-out controller stays reserved until reset instead of being reused. */
static int spi1_leave(const struct spi1_state *state)
{
    uint32_t interrupts;

    if (!spi1_write_idle())
        return 0;
    interrupts = spi1_mask_interrupts();
    SPI_WRITE(SPI_CTRL_OFFSET, state->ctrl);
    SPI_WRITE(SPI_ADDR_OFFSET, state->addr);
    SPI_WRITE(SPI_USER_OFFSET, state->user);
    SPI_WRITE(SPI_USER1_OFFSET, state->user1);
    SPI_WRITE(SPI_USER2_OFFSET, state->user2);
    SPI_WRITE(SPI_MOSI_DLEN_OFFSET, state->mosi_dlen);
    SPI_WRITE(SPI_MISO_DLEN_OFFSET, state->miso_dlen);
    SPI_WRITE(SPI_CACHE_FCTRL_OFFSET, state->cache_fctrl);
    for (unsigned word = 0; word < SPI_BUFFER_WORDS; ++word)
        SPI_WRITE(SPI_W0_OFFSET + word * 4u, state->buffer[word]);
    SPI_BARRIER();
    spi1_busy = 0;
    spi1_restore_interrupts(interrupts);
    return 1;
}

static int spi1_command(uint32_t command)
{
    uint32_t timeout = RESPECT_SPI_TRANSACTION_TIMEOUT;

    if (!spi1_write_idle())
        return 0;
    SPI_WRITE(SPI_CMD_OFFSET, command);
    SPI_BARRIER();
    while (SPI_READ(SPI_CMD_OFFSET) & command ||
           (SPI_READ(SPI_FSM_OFFSET) & SPI_FSM_BUSY)) {
        if (!--timeout)
            return 0;
    }
    SPI_BARRIER();
    return 1;
}

static int spi1_status(uint32_t *status)
{
    if (!spi1_command(SPI_FLASH_RDSR))
        return 0;
    *status = SPI_READ(SPI_RD_STATUS_OFFSET) & 0xffffu;
    return 1;
}

static int spi1_wait_ready(void)
{
    uint32_t timeout = RESPECT_SPI_FLASH_TIMEOUT;
    uint32_t status;

    do {
        if (!spi1_status(&status))
            return 0;
        if (!(status & SPI_STATUS_WIP))
            return !(status & SPI_STATUS_WEL);
    } while (--timeout);
    return 0;
}

static int spi1_write_enable(void)
{
    uint32_t status;

    if (!spi1_status(&status) || (status & SPI_STATUS_WIP))
        return 0;
    if (!spi1_command(SPI_FLASH_WREN) || !spi1_status(&status))
        return 0;
    return (status & SPI_STATUS_WEL) && !(status & SPI_STATUS_WIP);
}

static int storage_range(uint32_t offset, size_t size)
{
    return offset >= RESPECT_STORAGE_OFFSET &&
           offset <= RESPECT_STORAGE_OFFSET + STORAGE_BYTES &&
           size <= RESPECT_STORAGE_OFFSET + STORAGE_BYTES - offset;
}

/* Match the ESP-IDF S3 sequence: 24-bit address, no cache 4-byte command. */
static void spi1_set_address_24(uint32_t value)
{
    SPI_WRITE(SPI_CACHE_FCTRL_OFFSET,
              SPI_READ(SPI_CACHE_FCTRL_OFFSET) & ~SPI_CACHE_USR_CMD_4BYTE);
    SPI_WRITE(SPI_USER1_OFFSET,
              (SPI_READ(SPI_USER1_OFFSET) & ~SPI_USR_ADDR_BITLEN) |
              (23u << 26));
    SPI_WRITE(SPI_USER_OFFSET,
              (SPI_READ(SPI_USER_OFFSET) &
               ~(SPI_USR_DUMMY | SPI_USR_MISO | SPI_USR_MOSI)) |
              SPI_USR_ADDR);
    SPI_WRITE(SPI_ADDR_OFFSET, value);
}
#endif

/* Keep the board-validated READ 03 phases and its original idle check. */
static int spi1_read(void *context, uint32_t offset, void *out, size_t size)
{
    uint32_t saved_ctrl;
    uint32_t saved_addr;
    uint32_t saved_user;
    uint32_t saved_user1;
    uint32_t saved_user2;
    uint32_t saved_miso_dlen;
    uint8_t *bytes = (uint8_t *)out;

    (void)context;
    if (offset < STORE_OFFSET)
        return 0;
    if (offset < RESPECT_STORAGE_OFFSET ||
        offset > RESPECT_STORAGE_OFFSET + STORAGE_BYTES ||
        size > RESPECT_STORAGE_OFFSET + STORAGE_BYTES - offset ||
        (!out && size))
        return 0;
    if (!size)
        return 1;
#ifdef RESPECT_STORAGE_WRITE
    if (!spi1_reserve())
        return 0;
#endif

    saved_ctrl = SPI_READ(SPI_CTRL_OFFSET);
    saved_addr = SPI_READ(SPI_ADDR_OFFSET);
    saved_user = SPI_READ(SPI_USER_OFFSET);
    saved_user1 = SPI_READ(SPI_USER1_OFFSET);
    saved_user2 = SPI_READ(SPI_USER2_OFFSET);
    saved_miso_dlen = SPI_READ(SPI_MISO_DLEN_OFFSET);

    while (size) {
        size_t count = size > SPI_BUFFER_BYTES ? SPI_BUFFER_BYTES : size;
        unsigned timeout = 1000000u;

        if ((SPI_READ(SPI_CMD_OFFSET) & SPI_USR) ||
            (SPI_READ(SPI_FSM_OFFSET) & SPI_FSM_BUSY))
            goto fail;
        SPI_WRITE(SPI_CTRL_OFFSET,
                  SPI_READ(SPI_CTRL_OFFSET) &
                  ~(SPI_MEM_FREAD_QIO | SPI_MEM_FREAD_QUAD |
                    SPI_MEM_FREAD_DIO | SPI_MEM_FREAD_DUAL));
        SPI_WRITE(SPI_ADDR_OFFSET, offset);
        SPI_WRITE(SPI_USER2_OFFSET,
                  (SPI_READ(SPI_USER2_OFFSET) &
                   ~(SPI_USR_COMMAND_BITLEN | SPI_USR_COMMAND_VALUE)) |
                  (7u << 28) | SPI_COMMAND_READ);
        SPI_WRITE(SPI_USER1_OFFSET,
                  (SPI_READ(SPI_USER1_OFFSET) & ~SPI_USR_ADDR_BITLEN) |
                  (23u << 26));
        SPI_WRITE(SPI_MISO_DLEN_OFFSET,
                  (uint32_t)(count * 8u - 1u) & SPI_USR_MISO_DBITLEN);
        SPI_WRITE(SPI_USER_OFFSET, SPI_READ_PHASES);
        SPI_WRITE(SPI_CMD_OFFSET, SPI_USR);
        while ((SPI_READ(SPI_CMD_OFFSET) & SPI_USR) ||
               (SPI_READ(SPI_FSM_OFFSET) & SPI_FSM_BUSY)) {
            if (!--timeout)
                goto fail;
        }
        for (size_t n = 0; n < count; n += sizeof(uint32_t)) {
            uint32_t word = SPI_READ(SPI_W0_OFFSET + (uint32_t)(n & ~3u));
            size_t word_bytes = count - n;

            if (word_bytes > sizeof(uint32_t))
                word_bytes = sizeof(uint32_t);
            for (size_t byte = 0; byte < word_bytes; ++byte)
                bytes[n + byte] = (uint8_t)(word >> (byte * 8u));
        }
        bytes += count;
        offset += (uint32_t)count;
        size -= count;
    }

    SPI_WRITE(SPI_CTRL_OFFSET, saved_ctrl);
    SPI_WRITE(SPI_ADDR_OFFSET, saved_addr);
    SPI_WRITE(SPI_USER_OFFSET, saved_user);
    SPI_WRITE(SPI_USER1_OFFSET, saved_user1);
    SPI_WRITE(SPI_USER2_OFFSET, saved_user2);
    SPI_WRITE(SPI_MISO_DLEN_OFFSET, saved_miso_dlen);
#ifdef RESPECT_STORAGE_WRITE
    spi1_release();
#endif
    return 1;

fail:
    SPI_WRITE(SPI_CTRL_OFFSET, saved_ctrl);
    SPI_WRITE(SPI_ADDR_OFFSET, saved_addr);
    SPI_WRITE(SPI_USER_OFFSET, saved_user);
    SPI_WRITE(SPI_USER1_OFFSET, saved_user1);
    SPI_WRITE(SPI_USER2_OFFSET, saved_user2);
    SPI_WRITE(SPI_MISO_DLEN_OFFSET, saved_miso_dlen);
#ifdef RESPECT_STORAGE_WRITE
    spi1_release();
#endif
    return 0;
}

#ifdef RESPECT_STORAGE_WRITE
static int spi1_write(void *context, uint32_t offset, const void *data, size_t size)
{
    struct spi1_state state;
    const uint8_t *bytes = (const uint8_t *)data;
    int ok = 1;

    (void)context;
    if (offset < STORE_OFFSET || !storage_range(offset, size) || (!data && size))
        return 0;
    if (!size)
        return 1;
    if (!spi1_enter(&state))
        return 0;

    while (ok && size) {
        size_t page_bytes = SPI_PAGE_BYTES - offset % SPI_PAGE_BYTES;
        size_t count = size > SPI_BUFFER_BYTES ? SPI_BUFFER_BYTES : size;
        size_t words;

        if (count > page_bytes)
            count = page_bytes;
        words = (count + sizeof(uint32_t) - 1u) / sizeof(uint32_t);
        for (size_t word = 0; word < words; ++word) {
            uint32_t value = 0;
            size_t word_bytes = count - word * sizeof(uint32_t);

            if (word_bytes > sizeof(uint32_t))
                word_bytes = sizeof(uint32_t);
            for (size_t byte = 0; byte < word_bytes; ++byte)
                value |= (uint32_t)bytes[word * sizeof(uint32_t) + byte] << (byte * 8u);
            SPI_WRITE(SPI_W0_OFFSET + (uint32_t)word * 4u, value);
        }
        ok = spi1_write_enable();
        if (ok) {
            /* PP uses ADDR[23:0] for the address and ADDR[31:24] for length. */
            spi1_set_address_24(offset | ((uint32_t)count << 24));
            ok = spi1_command(SPI_FLASH_PP) && spi1_wait_ready();
        }
        bytes += count;
        offset += (uint32_t)count;
        size -= count;
    }
    return ok && spi1_leave(&state);
}

static int spi1_erase(void *context, uint32_t offset, size_t size)
{
    struct spi1_state state;
    int ok = 1;

    (void)context;
    if (offset < STORE_OFFSET || !storage_range(offset, size) ||
        offset % FLASH_SECTOR_BYTES || size % FLASH_SECTOR_BYTES)
        return 0;
    if (!size)
        return 1;
    if (!spi1_enter(&state))
        return 0;

    while (ok && size) {
        ok = spi1_write_enable();
        if (ok) {
            /* SE uses ADDR[23:0]; its transfer-length byte remains zero. */
            SPI_WRITE(SPI_CTRL_OFFSET, 0);
            spi1_set_address_24(offset);
            ok = spi1_command(SPI_FLASH_SE) && spi1_wait_ready();
        }
        offset += FLASH_SECTOR_BYTES;
        size -= FLASH_SECTOR_BYTES;
    }
    return ok && spi1_leave(&state);
}
#endif

static const struct flash_ops storage_ops = {
    .read = spi1_read,
#ifdef RESPECT_STORAGE_WRITE
    .write = spi1_write,
    .erase = spi1_erase,
#else
    .write = NULL,
    .erase = NULL,
#endif
};

static const struct flash storage = {
    .ops = &storage_ops,
    .context = NULL,
    .region = {
        .offset = RESPECT_STORAGE_OFFSET,
        .size = STORAGE_BYTES,
        .erase_size = FLASH_SECTOR_BYTES,
    },
};

const struct flash *board_storage(void)
{
    return &storage;
}
