#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "filesystem/flash.h"
#include "filesystem/layout.h"
#include "runtime/package.h"
#include "sha256.h"

enum { BANK_BYTES = 32768 };
static uint8_t nor[BANK_BYTES];
static int calc_checks, snake_checks;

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

static void install(const uint8_t *hype, size_t size, const char *offer)
{
    struct frame_result result = {0};
    char hex[65];
    static const char digits[] = "0123456789abcdef";
    uint8_t digest[32];
    storage_vm_digest(hype, size, digest);
    for (unsigned i = 0; i < 32; ++i) { hex[2 * i] = digits[digest[i] >> 4]; hex[2 * i + 1] = digits[digest[i] & 15]; }
    hex[64] = 0;
    assert(package_command(offer, hex, &result));
    assert(package_command("yes", "", &result));
    assert(package_command("begin", "", &result));
    for (size_t i = 0; i < size; ++i) {
        char chunk[3] = {digits[hype[i] >> 4], digits[hype[i] & 15], 0};
        assert(package_command("chunk", chunk, &result));
    }
    if (!package_command("install", "", &result)) {
        fprintf(stderr, "package install rejected: %s (%zu bytes)\n", offer, size);
        abort();
    }
}

static void check_apps(void)
{
    int32_t answer;
    assert(calculate('+', (6u << 16) | 7, &answer) && answer == 13);
    assert(calculate('+', (19u << 16) | 4, &answer) && answer == 23);
    assert(calculate('^', (7u << 16) | 2, &answer) && answer == 49);
    struct grid_frame grid;
    assert(game_open(&grid) && grid.cells[7][12] == 2);
    for (unsigned i = 0; i < 4; ++i) assert(vm_step(2, 0));
    assert(grid.cells[7][16] == 2 && grid.cells[15][0] == 5);
    assert(vm_step(3, 'a') && vm_step(2, 0) && grid.cells[6][16] == 2);
    assert(vm_step(3, 'r') && grid.cells[7][12] == 2 && game_close());
    assert(calc_checks == 4 && snake_checks == 2);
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
    package_storage(&flash);
    assert(!package_info(CALC_SLOT)->bytes && !package_info(SNAKE_SLOT)->bytes);
    if (!strcmp(argv[1], "install")) {
        size_t cn, sn;
        uint8_t *calc = load_file(argv[2], &cn), *snake = load_file(argv[3], &sn);
        install(calc, cn, "offer");
        install(snake, sn, "game-offer");
        check_apps();
        write_region(argv[4]);
        free(calc); free(snake);
        puts("storage-vm: real Wasm3 install, calculator, Snake and NOR image save passed");
    } else {
        restore_region(argv[2]);
        assert(package_restore(CALC_SLOT) && package_restore(SNAKE_SLOT));
        check_apps();
        puts("storage-vm: fresh-process NOR restore, calculator and Snake passed");
    }
    return 0;
}
