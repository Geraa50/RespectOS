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

#define SPI_CMD SPI_REG(0x00u)
#define SPI_ADDR SPI_REG(0x04u)
#define SPI_CTRL SPI_REG(0x08u)
#define SPI_USER SPI_REG(0x18u)
#define SPI_USER1 SPI_REG(0x1cu)
#define SPI_USER2 SPI_REG(0x20u)
#define SPI_MISO_DLEN SPI_REG(0x28u)
#define SPI_FSM SPI_REG(0x54u)
#define SPI_W0 SPI_REG(0x58u)

#define SPI_USR (1u << 18)
#define SPI_USR_COMMAND (1u << 31)
#define SPI_USR_ADDR (1u << 30)
#define SPI_USR_MISO (1u << 28)
#define SPI_USER_PHASES (SPI_USR_COMMAND | SPI_USR_ADDR | SPI_USR_MISO)
#define SPI_USR_COMMAND_BITLEN (0xfu << 28)
#define SPI_USR_COMMAND_VALUE 0xffffu
#define SPI_USR_ADDR_BITLEN (0x3fu << 26)
#define SPI_USR_MISO_DBITLEN 0x3ffu
#define SPI_MEM_FREAD_DIO (1u << 23)
#define SPI_MEM_FREAD_QUAD (1u << 20)
#define SPI_MEM_FREAD_DUAL (1u << 14)
#define SPI_MEM_FREAD_QIO (1u << 24)
#define SPI_TIMEOUT 1000000u

_Static_assert(RESPECT_STORAGE_OFFSET <= FLASH_BYTES - STORAGE_BYTES,
               "storage exceeds flash");
_Static_assert(RESPECT_STORAGE_OFFSET >= STORE_OFFSET,
               "storage precedes store");
_Static_assert((RESPECT_STORAGE_OFFSET & 0xfffu) == 0,
               "storage is not sector aligned");

static volatile uint32_t *const reg_cmd = (volatile uint32_t *)SPI_CMD;
static volatile uint32_t *const reg_addr = (volatile uint32_t *)SPI_ADDR;
static volatile uint32_t *const reg_ctrl = (volatile uint32_t *)SPI_CTRL;
static volatile uint32_t *const reg_user = (volatile uint32_t *)SPI_USER;
static volatile uint32_t *const reg_user1 = (volatile uint32_t *)SPI_USER1;
static volatile uint32_t *const reg_user2 = (volatile uint32_t *)SPI_USER2;
static volatile uint32_t *const reg_miso_dlen = (volatile uint32_t *)SPI_MISO_DLEN;
static volatile uint32_t *const reg_fsm = (volatile uint32_t *)SPI_FSM;
static volatile uint32_t *const reg_w0 = (volatile uint32_t *)SPI_W0;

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

    saved_ctrl = *reg_ctrl;
    saved_addr = *reg_addr;
    saved_user = *reg_user;
    saved_user1 = *reg_user1;
    saved_user2 = *reg_user2;
    saved_miso_dlen = *reg_miso_dlen;

    while (size) {
        size_t count = size > 64u ? 64u : size;
        unsigned timeout = SPI_TIMEOUT;

        if ((*reg_cmd & SPI_USR) || (*reg_fsm & 7u))
            goto fail;
        *reg_ctrl &= ~(SPI_MEM_FREAD_QIO | SPI_MEM_FREAD_QUAD |
                       SPI_MEM_FREAD_DIO | SPI_MEM_FREAD_DUAL);
        *reg_addr = offset;
        *reg_user2 = (*reg_user2 & ~(SPI_USR_COMMAND_BITLEN | SPI_USR_COMMAND_VALUE)) |
                     (7u << 28) | 0x03u;
        *reg_user1 = (*reg_user1 & ~SPI_USR_ADDR_BITLEN) | (23u << 26);
        *reg_miso_dlen = (uint32_t)(count * 8u - 1u) & SPI_USR_MISO_DBITLEN;
        *reg_user = (*reg_user & ~SPI_USER_PHASES) | SPI_USER_PHASES;
        *reg_cmd = SPI_USR;
        while ((*reg_cmd & SPI_USR) || (*reg_fsm & 7u)) {
            if (!--timeout)
                goto fail;
        }
        for (size_t n = 0; n < count; n += sizeof(uint32_t)) {
            uint32_t word = reg_w0[n / sizeof(uint32_t)];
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

    *reg_ctrl = saved_ctrl;
    *reg_addr = saved_addr;
    *reg_user = saved_user;
    *reg_user1 = saved_user1;
    *reg_user2 = saved_user2;
    *reg_miso_dlen = saved_miso_dlen;
    return 1;

fail:
    *reg_ctrl = saved_ctrl;
    *reg_addr = saved_addr;
    *reg_user = saved_user;
    *reg_user1 = saved_user1;
    *reg_user2 = saved_user2;
    *reg_miso_dlen = saved_miso_dlen;
    return 0;
}

static const struct flash_ops storage_ops = {
    .read = spi1_read,
    .write = NULL,
    .erase = NULL,
};

static const struct flash storage = {
    .ops = &storage_ops,
    .context = NULL,
    .region = {
        .offset = RESPECT_STORAGE_OFFSET,
        .size = STORAGE_BYTES,
        .erase_size = 0x1000u,
    },
};

const struct flash *board_storage(void)
{
    return &storage;
}
