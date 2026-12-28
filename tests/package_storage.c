#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "filesystem/banks.h"
#include "filesystem/flash.h"
#include "filesystem/layout.h"
#include "hal/storage.h"
#include "kernel/package_storage.h"
#include "runtime/package.h"
#include "sha256.h"

enum { BANK_REGION_BYTES = 32768, BANK_BYTES = 8192, HYPE_HEADER_BYTES = 52 };

extern const uint8_t calc_start[], calc_end[];
extern const uint8_t snake_start[], snake_end[];

static uint8_t nor[BANK_REGION_BYTES];
static int fail_write;
static size_t fail_write_bytes;
static uint8_t *offered_hype;
static size_t offered_size;
static const struct flash *board_flash;

const struct flash *board_storage(void)
{
    return board_flash;
}

static int nor_read(void *context, uint32_t offset, void *out, size_t size)
{
    (void)context;
    if (offset < STORE_OFFSET || offset - STORE_OFFSET > sizeof nor ||
        size > sizeof nor - (offset - STORE_OFFSET)) return 0;
    memcpy(out, nor + offset - STORE_OFFSET, size);
    return 1;
}

static int nor_write(void *context, uint32_t offset, const void *data, size_t size)
{
    (void)context;
    if (fail_write || offset < STORE_OFFSET || offset - STORE_OFFSET > sizeof nor ||
        size > sizeof nor - (offset - STORE_OFFSET)) return 0;
    const uint8_t *src = data;
    size_t at = offset - STORE_OFFSET;
    size_t count = fail_write && fail_write_bytes < size ? fail_write_bytes : size;
    for (size_t i = 0; i < count; ++i) {
        if ((nor[at + i] & src[i]) != src[i]) return 0;
        nor[at + i] &= src[i];
    }
    return !fail_write;
}

static int nor_erase(void *context, uint32_t offset, size_t size)
{
    (void)context;
    if (offset < STORE_OFFSET || offset - STORE_OFFSET > sizeof nor ||
        size > sizeof nor - (offset - STORE_OFFSET) ||
        (offset - STORE_OFFSET) % FLASH_SECTOR_BYTES || size % FLASH_SECTOR_BYTES)
        return 0;
    memset(nor + offset - STORE_OFFSET, 0xff, size);
    return 1;
}

void vm_init(void) {}
int vm_studio(const uint8_t *code, unsigned length, struct studio_frame *frame)
{ (void)code; (void)length; (void)frame; return 0; }
unsigned vm_cleanup(void) { return 0; }
const char *vm_event(const uint8_t *code, unsigned length, unsigned type,
                     unsigned value, struct frame_result *result)
{
    assert(code != NULL && length != 0 && type == '+' && value == ((6u << 16) | 7));
    result->answer = 13;
    return NULL;
}
const char *vm_run(const uint8_t *code, unsigned length, unsigned value,
                   struct frame_result *result)
{
    (void)code; (void)length; (void)value; (void)result;
    return NULL;
}
int vm_play(const uint8_t *code, unsigned length, struct grid_frame *grid)
{
    assert(code != NULL && length != 0);
    grid->serial = 2;
    return 1;
}
int vm_step(unsigned type, unsigned value) { (void)type; (void)value; return 1; }
int vm_close(void) { return 1; }

static void put32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static void make_hype(uint8_t *out, size_t *out_size, enum slot slot,
                      unsigned revision, uint8_t code, int corrupt_digest)
{
    const uint8_t *manifest = slot == SNAKE_SLOT ? snake_start : calc_start;
    size_t manifest_size = (size_t)((slot == SNAKE_SLOT ? snake_end : calc_end) -
                                    manifest);
    size_t total = HYPE_HEADER_BYTES + manifest_size + 1;
    memset(out, 0, total);
    memcpy(out, "HYPE\1\0\0\0", 8);
    put32(out + 8, (uint32_t)manifest_size);
    put32(out + 12, 1);
    memcpy(out + HYPE_HEADER_BYTES, manifest, manifest_size);
    if (slot == CALC_SLOT) out[HYPE_HEADER_BYTES + manifest_size - 4] = (uint8_t)('0' + revision);
    out[total - 1] = code;
    SHA256_CTX ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, out, 20);
    sha256_update(&ctx, out + HYPE_HEADER_BYTES, total - HYPE_HEADER_BYTES);
    sha256_final(&ctx, out + 20);
    if (corrupt_digest) out[20] ^= 0x80;
    *out_size = total;
}

static void package_digest(const uint8_t *hype, size_t size, uint8_t digest[32])
{
    SHA256_CTX ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, hype, 20);
    sha256_update(&ctx, hype + HYPE_HEADER_BYTES, size - HYPE_HEADER_BYTES);
    sha256_final(&ctx, digest);
}

static void hex_digest(const uint8_t digest[32], char out[65])
{
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 32; ++i) {
        out[2 * i] = hex[digest[i] >> 4];
        out[2 * i + 1] = hex[digest[i] & 15];
    }
    out[64] = '\0';
}

static void command_chunks(struct frame_result *result)
{
    assert(kernel_package_command("begin", "", result));
    for (size_t i = 0; i < offered_size; ++i) {
        char chunk[3] = {
            "0123456789abcdef"[offered_hype[i] >> 4],
            "0123456789abcdef"[offered_hype[i] & 15], '\0'
        };
        assert(kernel_package_command("chunk", chunk, result));
    }
}

static void install(const uint8_t *hype, size_t size, const char *offer)
{
    struct frame_result result = {0};
    uint8_t digest[32];
    char digest_hex[65];
    package_digest(hype, size, digest);
    hex_digest(digest, digest_hex);
    offered_hype = (uint8_t *)hype;
    offered_size = size;
    assert(kernel_package_command(offer, digest_hex, &result));
    assert(kernel_package_command("yes", "", &result));
    command_chunks(&result);
    assert(kernel_package_command("install", "", &result));
}

static void assert_app(enum slot slot, const uint8_t *hype, size_t size,
                       unsigned revision)
{
    const struct installed_app *app = package_info(slot);
    uint8_t digest[32];
    package_digest(hype, size, digest);
    assert(app->bytes == 1 && app->revision == revision);
    assert(!memcmp(app->digest, digest, sizeof app->digest));
}

int main(void)
{
    static const struct flash_ops ops = {nor_read, nor_write, nor_erase};
    static const struct flash_ops read_only_ops = {nor_read, NULL, NULL};
    const struct flash flash = {&ops, NULL,
        {STORE_OFFSET, BANK_REGION_BYTES, FLASH_SECTOR_BYTES}};
    const struct flash read_only = {&read_only_ops, NULL,
        {STORE_OFFSET, BANK_REGION_BYTES, FLASH_SECTOR_BYTES}};
    struct frame_result result = {0};
    uint8_t calc_old[4096], calc_new[4096], calc_next[4096];
    uint8_t snake_old[4096], snake_new[4096];
    uint8_t invalid[64];
    uint8_t snapshot[BANK_REGION_BYTES];
    size_t calc_old_size, calc_new_size, calc_next_size;
    size_t snake_old_size, snake_new_size;
    struct grid_frame grid;
    int32_t answer = 0;

    memset(nor, 0xff, sizeof nor);
    make_hype(calc_old, &calc_old_size, CALC_SLOT, 1, 0x11, 0);
    make_hype(calc_new, &calc_new_size, CALC_SLOT, 2, 0x12, 0);
    make_hype(calc_next, &calc_next_size, CALC_SLOT, 3, 0x13, 0);
    make_hype(snake_old, &snake_old_size, SNAKE_SLOT, 0, 0x21, 0);
    make_hype(snake_new, &snake_new_size, SNAKE_SLOT, 0, 0x22, 0);

    board_flash = &flash;
    assert(kernel_package_storage_init());

    /* Rollback republishes the previous package metadata and executable. */
    install(calc_old, calc_old_size, "offer");
    install(snake_old, snake_old_size, "game-offer");
    install(snake_new, snake_new_size, "game-offer");
    install(calc_new, calc_new_size, "offer");
    assert_app(CALC_SLOT, calc_new, calc_new_size, 2);
    assert_app(SNAKE_SLOT, snake_new, snake_new_size, 0);

    memcpy(snapshot + 2 * BANK_BYTES, nor + 2 * BANK_BYTES, 2 * BANK_BYTES);
    assert(kernel_package_command("rollback", "calc", &result));
    assert_app(CALC_SLOT, calc_old, calc_old_size, 1);
    assert(calculate('+', (6u << 16) | 7, &answer) && answer == 13);
    assert(kernel_package_restore(CALC_SLOT));
    assert_app(CALC_SLOT, calc_old, calc_old_size, 1);
    assert_app(SNAKE_SLOT, snake_new, snake_new_size, 0);
    assert(!memcmp(snapshot + 2 * BANK_BYTES, nor + 2 * BANK_BYTES, 2 * BANK_BYTES));
    assert(game_open(&grid) && grid.serial == 2 && game_close());

    /* The other slot remains rollable and keeps its own previous package. */
    install(calc_next, calc_next_size, "offer");
    memcpy(snapshot, nor, 2 * BANK_BYTES);
    assert(kernel_package_command("rollback", "snake", &result));
    assert_app(SNAKE_SLOT, snake_old, snake_old_size, 0);
    assert(game_open(&grid) && grid.serial == 2 && game_close());
    assert(kernel_package_restore(SNAKE_SLOT));
    assert_app(SNAKE_SLOT, snake_old, snake_old_size, 0);
    assert_app(CALC_SLOT, calc_next, calc_next_size, 3);
    assert(!memcmp(snapshot, nor, 2 * BANK_BYTES));

    /* A pending offer blocks rollback before the NOR bank is touched. */
    install(calc_old, calc_old_size, "offer");
    assert(kernel_package_command("offer", "0000000000000000000000000000000000000000000000000000000000000000",
                                  &result) == 3);
    memcpy(snapshot, nor, sizeof snapshot);
    assert(!kernel_package_command("rollback", "calc", &result));
    assert(!memcmp(snapshot, nor, sizeof snapshot));
    assert_app(CALC_SLOT, calc_old, calc_old_size, 1);
    assert(kernel_package_command("no", "", &result));

    /* An invalid previous package is rejected before any bank write. */
    memset(invalid, 0x5a, sizeof invalid);
    assert(banks_save(&flash, STORE_CALC, invalid, sizeof invalid));
    install(calc_new, calc_new_size, "offer");
    assert_app(CALC_SLOT, calc_new, calc_new_size, 2);
    memcpy(snapshot, nor, sizeof snapshot);
    assert(!kernel_package_command("rollback", "calc", &result));
    assert(!memcmp(snapshot, nor, sizeof snapshot));
    assert_app(CALC_SLOT, calc_new, calc_new_size, 2);

    /* An interrupted update leaves the previous bank readable and retryable. */
    install(calc_old, calc_old_size, "offer");
    install(calc_new, calc_new_size, "offer");
    offered_hype = calc_next;
    offered_size = calc_next_size;
    assert(kernel_package_command("offer", "0000000000000000000000000000000000000000000000000000000000000000",
                                  &result) == 3);
    assert(kernel_package_command("no", "", &result));
    install(calc_next, calc_next_size, "offer");
    fail_write = 1;
    fail_write_bytes = 20;
    assert(!kernel_package_command("install", "", &result));
    fail_write = 0;
    assert(kernel_package_restore(CALC_SLOT));
    assert(calculate('+', (6u << 16) | 7, &answer) && answer == 13);

    /* A read-only HAL can restore, but never erases or writes a bank. */
    memcpy(snapshot, nor, sizeof snapshot);
    board_flash = &read_only;
    assert(!kernel_package_storage_init());
    assert(kernel_package_restore(CALC_SLOT));
    assert(kernel_package_command("offer", "0000000000000000000000000000000000000000000000000000000000000000",
                                  &result) == 3);
    assert(kernel_package_command("yes", "", &result));
    offered_hype = calc_old;
    offered_size = calc_old_size;
    command_chunks(&result);
    assert(!kernel_package_command("install", "", &result));
    assert(!memcmp(snapshot, nor, sizeof snapshot));

    board_flash = &flash;
    assert(kernel_package_storage_init());
    make_hype(calc_old, &calc_old_size, CALC_SLOT, 1, 0x11, 1);
    offered_hype = calc_old;
    offered_size = calc_old_size;
    assert(kernel_package_command("offer", "0000000000000000000000000000000000000000000000000000000000000000",
                                  &result) == 3);
    assert(kernel_package_command("yes", "", &result));
    command_chunks(&result);
    assert(!kernel_package_command("install", "", &result));
    assert(!memcmp(snapshot, nor, sizeof snapshot));
    return 0;
}
