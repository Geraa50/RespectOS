#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "filesystem/banks.h"
#include "filesystem/flash.h"
#include "filesystem/layout.h"
#include "hal/storage.h"
#include "kernel/package_storage.h"
#include "runtime/package.h"
#include "sha256.h"

enum {
    BANK_BYTES = 32768,
    SLOT_BANK_BYTES = 16384,
    HYPE_HEADER_BYTES = 52,
    HYPE_LIMIT = 4096
};
static uint8_t nor[BANK_BYTES];
static int calc_checks, snake_checks;
static const struct flash *board_flash;

extern const uint8_t calc_start[], calc_end[];
extern const uint8_t snake_start[], snake_end[];

static void storage_vm_digest(const uint8_t *hype, size_t size, uint8_t *digest);

const struct flash *board_storage(void)
{
    return board_flash;
}

static uint32_t read_word(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static void write_word(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static void seal_package(uint8_t *hype, size_t size)
{
    storage_vm_digest(hype, size, hype + 20);
}

/* Check the same manifest profile and digest boundary as package.c. */
static void validate_package(const uint8_t *hype, size_t size, enum slot slot)
{
    uint8_t digest[32];
    assert(size >= HYPE_HEADER_BYTES && size <= HYPE_LIMIT);
    assert(!memcmp(hype, "HYPE\1\0\0\0", 8) && !read_word(hype + 16));
    size_t manifest_size = read_word(hype + 8), code_size = read_word(hype + 12);
    assert(manifest_size < size - HYPE_HEADER_BYTES);
    assert(code_size == size - HYPE_HEADER_BYTES - manifest_size);
    const uint8_t *manifest = hype + HYPE_HEADER_BYTES;
    if (slot == CALC_SLOT) {
        size_t profile_size = (size_t)(calc_end - calc_start);
        assert(manifest_size == profile_size);
        assert(!memcmp(manifest, calc_start, manifest_size - 4));
        assert(manifest[manifest_size - 4] >= '0' && manifest[manifest_size - 4] <= '9');
        assert(!memcmp(manifest + manifest_size - 3, "\"}\n", 3));
    } else {
        size_t profile_size = (size_t)(snake_end - snake_start);
        assert(slot == SNAKE_SLOT && manifest_size == profile_size);
        assert(!memcmp(manifest, snake_start, manifest_size));
    }
    storage_vm_digest(hype, size, digest);
    assert(!memcmp(hype + 20, digest, sizeof digest));
}

static uint8_t *make_variant(const uint8_t *fixture, size_t size, enum slot slot,
                             size_t *variant_size)
{
    static const uint8_t custom_section[] = {0, 6, 5, 'r', 'o', 'l', 'l', 'b'};
    validate_package(fixture, size, slot);
    size_t extra = slot == SNAKE_SLOT ? sizeof custom_section : 0;
    uint8_t *variant = malloc(size + extra);
    assert(variant && size + extra <= HYPE_LIMIT);
    memcpy(variant, fixture, size);
    if (slot == CALC_SLOT) {
        size_t revision = HYPE_HEADER_BYTES + read_word(fixture + 8) - 4;
        assert(variant[revision] >= '0' && variant[revision] <= '9');
        variant[revision] = variant[revision] == '9' ? '0' : variant[revision] + 1;
    } else {
        memcpy(variant + size, custom_section, sizeof custom_section);
        write_word(variant + 12, read_word(variant + 12) + (uint32_t)sizeof custom_section);
    }
    *variant_size = size + extra;
    seal_package(variant, *variant_size);
    validate_package(variant, *variant_size, slot);
    uint8_t fixture_digest[32], variant_digest[32];
    storage_vm_digest(fixture, size, fixture_digest);
    storage_vm_digest(variant, *variant_size, variant_digest);
    assert(memcmp(fixture_digest, variant_digest, sizeof fixture_digest));
    return variant;
}

static uint8_t *make_bad_manifest(const uint8_t *variant, size_t size, enum slot slot)
{
    static const char calc_id[] = "\"id\":\"calc\"", snake_id[] = "\"id\":\"snake\"";
    const char *id = slot == CALC_SLOT ? calc_id : snake_id;
    uint8_t *bad = malloc(size);
    assert(bad);
    memcpy(bad, variant, size);
    uint8_t *at = NULL;
    for (size_t i = HYPE_HEADER_BYTES; i + strlen(id) <= size; ++i) {
        if (!memcmp(bad + i, id, strlen(id))) { at = bad + i + 6; break; }
    }
    assert(at && *at == id[6]);
    *at ^= 1;
    seal_package(bad, size);
    return bad;
}

static void assert_app(enum slot slot, const uint8_t *hype, size_t size)
{
    uint8_t digest[32];
    const struct installed_app *app = package_info(slot);
    validate_package(hype, size, slot);
    storage_vm_digest(hype, size, digest);
    assert(app->bytes == read_word(hype + 12));
    assert(app->revision == (slot == CALC_SLOT
           ? (unsigned)(hype[HYPE_HEADER_BYTES + read_word(hype + 8) - 4] - '0') : 0));
    assert(!memcmp(app->digest, digest, sizeof app->digest));
}

static void assert_restored(enum slot slot, enum store_slot stored)
{
    uint8_t hype[HYPE_LIMIT], digest[32];
    size_t size;
    assert(banks_load(board_flash, stored, hype, sizeof hype, &size));
    validate_package(hype, size, slot);
    storage_vm_digest(hype, size, digest);
    const struct installed_app *app = package_info(slot);
    assert(app->bytes == read_word(hype + 12));
    assert(app->revision == (slot == CALC_SLOT
           ? (unsigned)(hype[HYPE_HEADER_BYTES + read_word(hype + 8) - 4] - '0') : 0));
    assert(!memcmp(app->digest, digest, sizeof app->digest));
    /* Rollback revoked the newer record, so no second package is selectable. */
    assert(!banks_load_previous(board_flash, stored, hype, sizeof hype, &size));
}

const char *vm_event_real(const uint8_t *, unsigned, unsigned, unsigned, struct frame_result *);
const char *vm_run_real(const uint8_t *, unsigned, unsigned, struct frame_result *);
int vm_play_real(const uint8_t *, unsigned, struct grid_frame *);
int vm_step_real(unsigned, unsigned);
int vm_close_real(void);
static void storage_vm_digest(const uint8_t *hype, size_t size, uint8_t *digest)
{
    assert(size >= 52);
    SHA256_CTX ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, hype, 20);
    sha256_update(&ctx, hype + 52, size - 52);
    sha256_final(&ctx, digest);
}

static int read_flash(void *ctx, uint32_t off, void *out, size_t n)
{
    (void)ctx;
    if (off < STORE_OFFSET || off - STORE_OFFSET > BANK_BYTES || n > BANK_BYTES - (off - STORE_OFFSET)) return 0;
    memcpy(out, nor + off - STORE_OFFSET, n);
    return 1;
}

static int write_flash(void *ctx, uint32_t off, const void *data, size_t n)
{
    (void)ctx;
    if (off < STORE_OFFSET || off - STORE_OFFSET > BANK_BYTES || n > BANK_BYTES - (off - STORE_OFFSET)) return 0;
    const uint8_t *p = data;
    size_t at = off - STORE_OFFSET;
    for (size_t i = 0; i < n; ++i) {
        if ((nor[at + i] & p[i]) != p[i]) return 0;
        nor[at + i] &= p[i];
    }
    return 1;
}

static int erase_flash(void *ctx, uint32_t off, size_t n)
{
    (void)ctx;
    if (off < STORE_OFFSET || off - STORE_OFFSET > BANK_BYTES || n > BANK_BYTES - (off - STORE_OFFSET) ||
        (off - STORE_OFFSET) % FLASH_SECTOR_BYTES || n % FLASH_SECTOR_BYTES) return 0;
    memset(nor + off - STORE_OFFSET, 0xff, n);
    return 1;
}

void vm_init(void) {}
unsigned vm_cleanup(void) { return 0; }

const char *vm_event(const uint8_t *code, unsigned n, unsigned type, unsigned value, struct frame_result *out)
{
    const char *err = vm_event_real(code, n, type, value, out);
    if (!err) ++calc_checks;
    return err;
}

int vm_play(const uint8_t *code, unsigned n, struct grid_frame *grid)
{
    int ok = vm_play_real(code, n, grid);
    if (ok) ++snake_checks;
    return ok;
}

int vm_step(unsigned type, unsigned value) { return vm_step_real(type, value); }
int vm_close(void) { return vm_close_real(); }
static uint8_t *load_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    assert(f && fseek(f, 0, SEEK_END) == 0);
    long length = ftell(f);
    assert(length > 0 && fseek(f, 0, SEEK_SET) == 0);
    uint8_t *data = malloc((size_t)length);
    assert(data && fread(data, 1, (size_t)length, f) == (size_t)length);
    assert(fclose(f) == 0);
    *size = (size_t)length;
    return data;
}

static void write_region(const char *path)
{
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(nor, 1, sizeof nor, f) == sizeof nor && fclose(f) == 0);
}

static void restore_region(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f && fread(nor, 1, sizeof nor, f) == sizeof nor && fgetc(f) == EOF && fclose(f) == 0);
}

static int try_install(const uint8_t *hype, size_t size, const char *offer)
{
    struct frame_result result = {0};
    char hex[65];
    static const char digits[] = "0123456789abcdef";
    uint8_t digest[32];
    storage_vm_digest(hype, size, digest);
    for (unsigned i = 0; i < 32; ++i) { hex[2 * i] = digits[digest[i] >> 4]; hex[2 * i + 1] = digits[digest[i] & 15]; }
    hex[64] = 0;
    assert(kernel_package_command(offer, hex, &result));
    assert(kernel_package_command("yes", "", &result));
    assert(kernel_package_command("begin", "", &result));
    for (size_t i = 0; i < size; ++i) {
        char chunk[3] = {digits[hype[i] >> 4], digits[hype[i] & 15], 0};
        assert(kernel_package_command("chunk", chunk, &result));
    }
    return kernel_package_command("install", "", &result);
}

static void install(const uint8_t *hype, size_t size, const char *offer)
{
    if (!try_install(hype, size, offer)) {
        fprintf(stderr, "package install rejected: %s (%zu bytes)\n", offer, size);
        abort();
    }
}

static void check_apps(void)
{
    int32_t answer;
    calc_checks = snake_checks = 0;
    assert(calculate('+', (6u << 16) | 7, &answer) && answer == 13);
    assert(calculate('+', (19u << 16) | 4, &answer) && answer == 23);
    assert(calculate('^', (7u << 16) | 2, &answer) && answer == 49);
    struct grid_frame grid;
    assert(game_open(&grid) && grid.cells[7][12] == 2);
    for (unsigned i = 0; i < 4; ++i) assert(vm_step(2, 0));
    assert(grid.cells[7][16] == 2 && grid.cells[15][0] == 5);
    assert(vm_step(3, 'a') && vm_step(2, 0) && grid.cells[6][16] == 2);
    assert(vm_step(3, 'r') && grid.cells[7][12] == 2 && game_close());
    assert(calc_checks == 3 && snake_checks == 1);
}

int main(int argc, char **argv)
{
    if (!((argc == 5 && !strcmp(argv[1], "install")) ||
          (argc == 3 && !strcmp(argv[1], "open")))) {
        fprintf(stderr, "usage: %s install CALC SNAKE NOR | open NOR\n", argv[0]);
        return 1;
    }
    static const struct flash_ops ops = {read_flash, write_flash, erase_flash};
    const struct flash flash = {&ops, NULL, {STORE_OFFSET, BANK_BYTES, FLASH_SECTOR_BYTES}};
    memset(nor, 0xff, sizeof nor);
    board_flash = &flash;
    assert(kernel_package_storage_init());
    assert(!package_info(CALC_SLOT)->bytes && !package_info(SNAKE_SLOT)->bytes);
    if (!strcmp(argv[1], "install")) {
        struct frame_result result = {0};
        uint8_t snapshot[BANK_BYTES];
        size_t cn, sn, cnv, snv;
        uint8_t *calc = load_file(argv[2], &cn), *snake = load_file(argv[3], &sn);
        uint8_t *calc_variant = make_variant(calc, cn, CALC_SLOT, &cnv);
        uint8_t *snake_variant = make_variant(snake, sn, SNAKE_SLOT, &snv);

        install(calc, cn, "offer");
        install(snake, sn, "game-offer");
        assert_app(CALC_SLOT, calc, cn);
        assert_app(SNAKE_SLOT, snake, sn);

        /* Profile and digest failures never publish or touch either bank. */
        memcpy(snapshot, nor, sizeof snapshot);
        uint8_t *bad_manifest = make_bad_manifest(calc_variant, cnv, CALC_SLOT);
        assert(!try_install(bad_manifest, cnv, "offer"));
        free(bad_manifest);
        assert_app(CALC_SLOT, calc, cn);
        assert_app(SNAKE_SLOT, snake, sn);
        assert(!memcmp(snapshot, nor, sizeof snapshot));

        uint8_t *bad_digest = malloc(snv);
        assert(bad_digest);
        memcpy(bad_digest, snake_variant, snv);
        bad_digest[20] ^= 1;
        assert(!try_install(bad_digest, snv, "game-offer"));
        free(bad_digest);
        assert_app(CALC_SLOT, calc, cn);
        assert_app(SNAKE_SLOT, snake, sn);
        assert(!memcmp(snapshot, nor, sizeof snapshot));

        install(calc_variant, cnv, "offer");
        install(snake_variant, snv, "game-offer");
        assert_app(CALC_SLOT, calc_variant, cnv);
        assert_app(SNAKE_SLOT, snake_variant, snv);
        check_apps();

        /* CALC rollback is immediate and leaves both SNAKE banks untouched. */
        memcpy(snapshot, nor + SLOT_BANK_BYTES, SLOT_BANK_BYTES);
        assert(kernel_package_command("rollback", "calc", &result));
        assert_app(CALC_SLOT, calc, cn);
        assert_app(SNAKE_SLOT, snake_variant, snv);
        assert(!memcmp(snapshot, nor + SLOT_BANK_BYTES, SLOT_BANK_BYTES));
        check_apps();

        /* SNAKE rollback is independent and leaves the restored CALC intact. */
        memcpy(snapshot, nor, SLOT_BANK_BYTES);
        assert(kernel_package_command("rollback", "snake", &result));
        assert_app(CALC_SLOT, calc, cn);
        assert_app(SNAKE_SLOT, snake, sn);
        assert(!memcmp(snapshot, nor, SLOT_BANK_BYTES));
        check_apps();

        write_region(argv[4]);
        free(calc_variant); free(snake_variant);
        free(calc); free(snake);
        puts("storage-vm: real Wasm3 distinct install and rollback passed");
    } else {
        restore_region(argv[2]);
        assert(kernel_package_restore(CALC_SLOT) && kernel_package_restore(SNAKE_SLOT));
        assert_restored(CALC_SLOT, STORE_CALC);
        assert_restored(SNAKE_SLOT, STORE_SNAKE);
        check_apps();
        puts("storage-vm: fresh-process rollback restore and slot isolation passed");
    }
    return 0;
}
