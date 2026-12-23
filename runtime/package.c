#include <string.h>
#include "sha256.h"
#include "package.h"
#ifdef RESPECT_STORAGE
#include "filesystem/banks.h"
#endif

extern const uint8_t profile_start[], profile_end[];
extern const uint8_t calc_start[], calc_end[];
extern const uint8_t snake_start[], snake_end[];
static uint8_t game[4096];
static struct installed_app apps[SLOT_COUNT];
const struct installed_app *package_info(enum slot slot)
{
    return &apps[slot];
}
static uint8_t calculator[4096];
static uint8_t staging[4096], installed[4096];
static unsigned received;
static enum { IDLE, OFFERED, ACCEPTED } offer;
static uint8_t proposed[32];
#ifdef RESPECT_STORAGE
static const struct flash *package_flash;
#endif

static unsigned word(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

static int digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int append(const char *s)
{
    if (!received || !*s) return 0;
    unsigned n = received - 1;
    received = 0;
    while (*s) {
        int hi = digit(*s++), lo = digit(*s++);
        if (hi < 0 || lo < 0 || n >= sizeof staging) return 0;
        staging[n++] = hi * 16 + lo;
    }
    received = n + 1;
    return 1;
}

static int game_offer;
static int propose(const char *s, int snake)
{
    if (strlen(s) != 64 || offer != IDLE) return 0;
    for (unsigned i = 0; i < sizeof proposed; ++i) {
        int hi = digit(*s++), lo = digit(*s++);
        if (hi < 0 || lo < 0) return 0;
        proposed[i] = hi * 16 + lo;
    }
    received = 0;
    offer = OFFERED;
    game_offer = snake;
    return snake ? 4 : 3;
}

static int run(const uint8_t *code, unsigned n, unsigned value, struct frame_result *result)
{
    const char *error = vm_run(code, n, value, result);
    unsigned remaining = vm_cleanup();
    return !error && !remaining;
}

struct candidate {
    enum slot slot;
    const uint8_t *code;
    unsigned bytes, revision;
    uint8_t digest[32];
};

static int prepare(struct frame_result *result, enum slot expected,
                   struct candidate *candidate)
{
    unsigned size = received ? received - 1 : 0;
    received = 0;
    if (size < 52 || memcmp(staging, "HYPE\1\0\0\0", 8) || word(staging + 16)) return 0;
    unsigned m = word(staging + 8), n = word(staging + 12);
    if (m >= size - 52 || n != size - 52 - m) return 0;
    const uint8_t *raw = staging + 52;
    int calc = m == (uintptr_t)calc_end - (uintptr_t)calc_start &&
        !memcmp(raw, calc_start, m - 4) && !memcmp(raw + m - 3, "\"}\n", 3) &&
        raw[m - 4] >= '0' && raw[m - 4] <= '9';
    int snake = m == (uintptr_t)snake_end - (uintptr_t)snake_start && !memcmp(raw, snake_start, m);
    if (!snake && !calc && (m != (uintptr_t)profile_end - (uintptr_t)profile_start ||
                  memcmp(raw, profile_start, m))) return 0;
    enum slot slot = snake ? SNAKE_SLOT : calc ? CALC_SLOT : PROBE_SLOT;
    if (expected != SLOT_COUNT && slot != expected) return 0;
    SHA256_CTX ctx;
    uint8_t digest[32];
    sha256_init(&ctx);
    sha256_update(&ctx, staging, 20);
    sha256_update(&ctx, staging + 52, size - 52);
    sha256_final(&ctx, digest);
    if (memcmp(staging + 20, digest, 32)) return 0;
    if (offer == ACCEPTED && (!(game_offer ? snake : calc) || memcmp(proposed, digest, 32))) return 0;
    const uint8_t *code = staging + 52 + m;
    if (snake) {
        struct grid_frame trial;
        int ok = vm_play(code, n, &trial) && vm_step(2, 0) && vm_close();
        if (vm_cleanup() || !ok || trial.serial < 2) return 0;
    } else if (calc) {
        const char *error = vm_event(code, n, '+', (6u << 16) | 7, result);
        if (vm_cleanup() || error || result->answer != 13) return 0;
    } else {
        if (!run(code, n, 0, result)) return 0;
    }
    candidate->slot = slot;
    candidate->code = code;
    candidate->bytes = n;
    candidate->revision = calc ? raw[m - 4] - '0' : 0;
    memcpy(candidate->digest, digest, sizeof candidate->digest);
    return 1;
}

static void publish(const struct candidate *candidate)
{
    if (candidate->slot == SNAKE_SLOT) memcpy(game, candidate->code, candidate->bytes);
    else if (candidate->slot == CALC_SLOT) memcpy(calculator, candidate->code, candidate->bytes);
    else memcpy(installed, candidate->code, candidate->bytes);
    struct installed_app *app = &apps[candidate->slot];
    app->bytes = candidate->bytes;
    app->revision = candidate->revision;
    memcpy(app->digest, candidate->digest, sizeof app->digest);
}

static int install(struct frame_result *result, enum slot expected, int persist)
{
#ifndef RESPECT_STORAGE
    (void)persist;
#endif
    struct candidate candidate;
    if (!prepare(result, expected, &candidate)) return 0;
#ifdef RESPECT_STORAGE
    if (persist && package_flash && (candidate.slot == CALC_SLOT || candidate.slot == SNAKE_SLOT) &&
        !banks_save(package_flash, candidate.slot == CALC_SLOT ? STORE_CALC : STORE_SNAKE,
                    staging, word(staging + 8) + word(staging + 12) + 52)) return 0;
#endif
    publish(&candidate);
    return 1;
}

#ifdef RESPECT_STORAGE
void package_storage(const struct flash *flash)
{
    package_flash = flash;
}

int package_restore(enum slot slot)
{
    enum store_slot stored;
    struct frame_result result;
    size_t length;

    if (!package_flash || (slot != CALC_SLOT && slot != SNAKE_SLOT) ||
        offer != IDLE || received) return 0;
    stored = slot == CALC_SLOT ? STORE_CALC : STORE_SNAKE;
    if (!banks_load(package_flash, stored, staging, sizeof staging, &length) ||
        length > sizeof staging) return 0;
    received = (unsigned)length + 1;
    offer = IDLE;
    return install(&result, slot, 0);
}

static int rollback(enum slot slot, struct frame_result *result)
{
    enum store_slot stored;
    struct candidate candidate;
    size_t length;

    if (!package_flash || !package_flash->ops || !package_flash->ops->read ||
        !package_flash->ops->write || offer != IDLE || received ||
        (slot != CALC_SLOT && slot != SNAKE_SLOT)) return 0;
    stored = slot == CALC_SLOT ? STORE_CALC : STORE_SNAKE;
    if (!banks_load_previous(package_flash, stored, staging, sizeof staging, &length) ||
        length > sizeof staging) return 0;
    received = (unsigned)length + 1;
    if (!prepare(result, slot, &candidate)) return 0;
    if (!banks_rollback(package_flash, stored)) return 0;
    publish(&candidate);
    return 1;
}
#endif

int game_open(struct grid_frame *grid)
{
    unsigned game_size = apps[SNAKE_SLOT].bytes;
    if (game_size && vm_play(game, game_size, grid)) return 1;
    vm_cleanup();
    return 0;
}

int game_close(void)
{
    int ok = vm_close();
    return !vm_cleanup() && ok;
}

int calculate(unsigned op, unsigned operands, int32_t *answer)
{
    unsigned calculator_size = apps[CALC_SLOT].bytes;
    if (!calculator_size) return 0;
    struct frame_result result;
    const char *error = vm_event(calculator, calculator_size, op, operands, &result);
    if (vm_cleanup() || error) return 0;
    *answer = result.answer;
    return 1;
}

int package_command(const char *cmd, const char *args, struct frame_result *result)
{
    if (!strcmp(cmd, "rollback")) {
#ifdef RESPECT_STORAGE
        if (!strcmp(args, "calc")) return rollback(CALC_SLOT, result);
        if (!strcmp(args, "snake")) return rollback(SNAKE_SLOT, result);
#endif
        return 0;
    }
    if (!strcmp(cmd, "offer")) return propose(args, 0);
    if (!strcmp(cmd, "game-offer")) return propose(args, 1);
    if (!strcmp(cmd, "no") && !*args) {
        received = 0;
        offer = IDLE;
        return 1;
    }
    if (!strcmp(cmd, "yes") && !*args && offer == OFFERED) {
        offer = ACCEPTED;
        return 1;
    }
    if (offer == OFFERED && strcmp(cmd, "run")) return 0;
    if (!strcmp(cmd, "begin") && !*args) { received = 1; return 1; }
    if (!strcmp(cmd, "chunk")) return append(args);
    if (!strcmp(cmd, "install") && !*args) {
        int ok = install(result, SLOT_COUNT,
#ifdef RESPECT_STORAGE
                         offer == ACCEPTED
#else
                         0
#endif
                         );
        offer = IDLE;
        return ok;
    }
    unsigned active = apps[PROBE_SLOT].bytes;
    if (strcmp(cmd, "run") || !active || !*args) return 0;
    unsigned value = 0;
    while (*args) {
        if (*args < '0' || *args > '9') return 0;
        value = value * 10 + *args++ - '0';
        if (value > 65535) return 0;
    }
    return run(installed, active, value, result) ? 2 : 0;
}
