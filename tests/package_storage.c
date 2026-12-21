#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "filesystem/flash.h"
#include "filesystem/layout.h"
#include "runtime/package.h"
#include "sha256.h"

enum { BANK_REGION_BYTES = 32768, HYPE_HEADER_BYTES = 52 };

extern const uint8_t calc_start[], calc_end[];

static uint8_t nor[BANK_REGION_BYTES];
static int fail_write;
static uint8_t *offered_hype;
static size_t offered_size;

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
    for (size_t i = 0; i < size; ++i) {
        if ((nor[at + i] & src[i]) != src[i]) return 0;
        nor[at + i] &= src[i];
    }
    return 1;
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
    (void)code; (void)length; (void)grid;
    return 0;
}
int vm_step(unsigned type, unsigned value) { (void)type; (void)value; return 0; }
int vm_close(void) { return 0; }

static void put32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static void make_hype(uint8_t *out, size_t *out_size, int corrupt_digest)
{
    size_t manifest_size = (size_t)(calc_end - calc_start);
    static const uint8_t code[] = {0x00};
    size_t total = HYPE_HEADER_BYTES + manifest_size + sizeof code;
    memset(out, 0, total);
    memcpy(out, "HYPE\1\0\0\0", 8);
    put32(out + 8, (uint32_t)manifest_size);
    put32(out + 12, sizeof code);
    memcpy(out + HYPE_HEADER_BYTES, calc_start, manifest_size);
    memcpy(out + HYPE_HEADER_BYTES + manifest_size, code, sizeof code);
    SHA256_CTX ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, out, 20);
    sha256_update(&ctx, out + HYPE_HEADER_BYTES, total - HYPE_HEADER_BYTES);
    sha256_final(&ctx, out + 20);
    if (corrupt_digest) out[20] ^= 0x80;
    *out_size = total;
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
    assert(package_command("begin", "", result));
    for (size_t i = 0; i < offered_size; ++i) {
        char chunk[3] = {
            "0123456789abcdef"[offered_hype[i] >> 4],
            "0123456789abcdef"[offered_hype[i] & 15], '\0'
        };
        assert(package_command("chunk", chunk, result));
    }
}

int main(void)
{
    static const struct flash_ops ops = {nor_read, nor_write, nor_erase};
    const struct flash flash = {&ops, NULL,
        {STORE_OFFSET, BANK_REGION_BYTES, FLASH_SECTOR_BYTES}};
    struct frame_result result = {0};
    uint8_t hype[4096];
    size_t hype_size;
    char digest_hex[65];

    memset(nor, 0xff, sizeof nor);
    make_hype(hype, &hype_size, 0);
    offered_hype = hype;
    offered_size = hype_size;
    SHA256_CTX ctx;
    uint8_t digest[32];
    sha256_init(&ctx);
    sha256_update(&ctx, hype, 20);
    sha256_update(&ctx, hype + HYPE_HEADER_BYTES, hype_size - HYPE_HEADER_BYTES);
    sha256_final(&ctx, digest);
    hex_digest(digest, digest_hex);

    package_storage(&flash);
    assert(package_command("offer", digest_hex, &result) == 3);
    assert(package_command("yes", "", &result));
    command_chunks(&result);
    assert(package_command("install", "", &result));
    assert(package_info(CALC_SLOT)->bytes == 1);
    int32_t answer = 0;
    assert(calculate('+', (6u << 16) | 7, &answer) && answer == 13);

    memset(nor, 0xff, sizeof nor);
    package_storage(&flash);
    assert(package_command("offer", digest_hex, &result) == 3);
    assert(package_command("yes", "", &result));
    command_chunks(&result);
    fail_write = 1;
    assert(!package_command("install", "", &result));
    fail_write = 0;
    assert(!package_restore(CALC_SLOT));

    assert(package_command("offer", digest_hex, &result) == 3);
    assert(package_command("yes", "", &result));
    command_chunks(&result);
    assert(package_command("install", "", &result));
    assert(package_restore(CALC_SLOT));

    make_hype(hype, &hype_size, 1);
    offered_hype = hype;
    offered_size = hype_size;
    assert(package_command("offer", digest_hex, &result) == 3);
    assert(package_command("yes", "", &result));
    command_chunks(&result);
    assert(!package_command("install", "", &result));
    return 0;
}
