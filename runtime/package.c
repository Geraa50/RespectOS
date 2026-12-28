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
static struct studio_app studio_apps[STUDIO_SLOTS];
static uint8_t studio_code[STUDIO_SLOTS][sizeof staging];
static int studio_running, game_running;

const struct studio_app *package_studio_info(unsigned index)
{
    return index < STUDIO_SLOTS && studio_apps[index].info.bytes ? &studio_apps[index] : NULL;
}

static int id_char(unsigned char c, unsigned i)
{
    return (c >= 'a' && c <= 'z') || (i && ((c >= '0' && c <= '9') || c == '_'));
}

int studio_id_valid(const char *id)
{
    unsigned n = 0;
    while (id_char(id[n], n)) if (++n > STUDIO_ID_MAX) return 0;
    return n && !id[n] && strcmp(id, "probe") && strcmp(id, "calc") && strcmp(id, "snake");
}

static int studio_manifest(const uint8_t *raw, unsigned len, char *id)
{
    static const char prefix[] = "{\"id\":\"";
    static const char middle[] = "\",\"name\":\"";
    static const char suffix[] = "\",\"version\":\"0.1.0\",\"sdk_version\":\"0.3\","
        "\"runtime\":\"wasm32\",\"entry\":\"app_start\",\"permissions\":[],\"background\":false,"
        "\"commands\":[],\"assets\":[],\"memory_limit_kib\":64}";
    if (len < sizeof prefix - 1 || memcmp(raw, prefix, sizeof prefix - 1)) return 0;
    raw += sizeof prefix - 1;
    len -= sizeof prefix - 1;
    unsigned n = 0;
    while (n < len && n < STUDIO_ID_MAX && id_char(raw[n], n)) {
        id[n] = raw[n];
        ++n;
    }
    id[n] = 0;
    return studio_id_valid(id) && len == 2*n + sizeof middle + sizeof suffix - 2 &&
        !memcmp(raw + n, middle, sizeof middle - 1) &&
        !memcmp(raw + n + sizeof middle - 1, id, n) &&
        !memcmp(raw + 2*n + sizeof middle - 1, suffix, sizeof suffix - 1);
}

static unsigned studio_index(const char *id, int allow_empty)
{
    unsigned empty = STUDIO_SLOTS;
    for (unsigned i = 0; i < STUDIO_SLOTS; ++i) {
        if (!strcmp(studio_apps[i].id, id)) return i;
        if (!studio_apps[i].info.bytes && empty == STUDIO_SLOTS) empty = i;
    }
    return allow_empty ? empty : STUDIO_SLOTS;
}
static unsigned received;
static enum { IDLE, OFFERED, ACCEPTED } offer;
static uint8_t proposed[32];

int package_offer_pending(void)
{
    return offer != IDLE;
}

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
    char id[STUDIO_ID_MAX + 1];
    unsigned index;
};

static int prepare(struct frame_result *result, enum slot expected,
                   const char *id, struct candidate *candidate)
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
    int probe = m == (uintptr_t)profile_end - (uintptr_t)profile_start && !memcmp(raw, profile_start, m);
    enum slot slot = snake ? SNAKE_SLOT : calc ? CALC_SLOT : probe ? PROBE_SLOT : SLOT_COUNT;
    if (expected != SLOT_COUNT && slot != expected) return 0;
    if (slot == SLOT_COUNT) {
        if (offer != IDLE || !studio_manifest(raw, m, candidate->id) ||
            (*id && strcmp(id, candidate->id))) return 0;
        candidate->index = studio_index(candidate->id, 1);
        if (candidate->index == STUDIO_SLOTS) return 0;
    } else if (*id) return 0;
    SHA256_CTX ctx;
    uint8_t digest[32];
    sha256_init(&ctx);
    sha256_update(&ctx, staging, 20);
    sha256_update(&ctx, staging + 52, size - 52);
    sha256_final(&ctx, digest);
    if (memcmp(staging + 20, digest, 32)) return 0;
    if (offer == ACCEPTED && (!(game_offer ? snake : calc) || memcmp(proposed, digest, 32))) return 0;
    const uint8_t *code = staging + 52 + m;
    if (slot == SLOT_COUNT) {
        struct studio_frame trial;
        int ok = vm_studio(code, n, &trial) && vm_step(1, '+') && vm_step(1, '-') &&
            vm_step(1, 'r') && vm_close();
        if (vm_cleanup() || !ok) return 0;
    } else if (snake) {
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
    struct installed_app *app;
    if (candidate->slot == SLOT_COUNT) {
        unsigned i = candidate->index;
        memcpy(studio_code[i], candidate->code, candidate->bytes);
        memcpy(studio_apps[i].id, candidate->id, strlen(candidate->id) + 1);
        app = &studio_apps[i].info;
    } else {
        uint8_t *code = candidate->slot == SNAKE_SLOT ? game :
                        candidate->slot == CALC_SLOT ? calculator : installed;
        memcpy(code, candidate->code, candidate->bytes);
        app = &apps[candidate->slot];
    }
    app->bytes = candidate->bytes;
    app->revision = candidate->revision;
    memcpy(app->digest, candidate->digest, sizeof app->digest);
}

static int install(struct frame_result *result, enum slot expected, int persist, const char *id)
{
#ifndef RESPECT_STORAGE
    (void)persist;
#endif
    struct candidate candidate;
    if (!prepare(result, expected, id, &candidate)) return 0;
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
        offer != IDLE || received || studio_running || game_running) return 0;
    stored = slot == CALC_SLOT ? STORE_CALC : STORE_SNAKE;
    if (!banks_load(package_flash, stored, staging, sizeof staging, &length) ||
        length > sizeof staging) return 0;
    received = (unsigned)length + 1;
    offer = IDLE;
    return install(&result, slot, 0, "");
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
    if (!prepare(result, slot, "", &candidate)) return 0;
    if (!banks_rollback(package_flash, stored)) return 0;
    publish(&candidate);
    return 1;
}
#endif

int game_open(struct grid_frame *grid)
{
    if (studio_running || game_running) return 0;
    unsigned game_size = apps[SNAKE_SLOT].bytes;
    if (game_size && vm_play(game, game_size, grid)) return game_running = 1;
    vm_cleanup();
    return 0;
}

int game_close(void)
{
    if (!game_running) return 0;
    game_running = 0;
    int ok = vm_close();
    return !vm_cleanup() && ok;
}

int studio_open(const char *id, struct studio_frame *frame)
{
    if (studio_running || game_running || !studio_id_valid(id)) return 0;
    unsigned i = studio_index(id, 0);
    if (i == STUDIO_SLOTS) return 0;
    if (vm_studio(studio_code[i], studio_apps[i].info.bytes, frame)) return studio_running = 1;
    vm_cleanup();
    return 0;
}

int studio_key_event(unsigned ascii)
{
    if (!studio_running || ascii < 32 || ascii > 126 || ascii == 'q') return 0;
    if (vm_step(1, ascii)) return 1;
    studio_running = 0;
    vm_cleanup();
    return 0;
}

int studio_close(void)
{
    if (!studio_running) return 0;
    studio_running = 0;
    int ok = vm_close();
    return !vm_cleanup() && ok;
}

int calculate(unsigned op, unsigned operands, int32_t *answer)
{
    unsigned calculator_size = apps[CALC_SLOT].bytes;
    if (!calculator_size || studio_running || game_running) return 0;
    struct frame_result result;
    const char *error = vm_event(calculator, calculator_size, op, operands, &result);
    if (vm_cleanup() || error) return 0;
    *answer = result.answer;
    return 1;
}

int package_command(const char *cmd, const char *args, struct frame_result *result)
{
    if (studio_running || game_running) return 0;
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
    if (!strcmp(cmd, "install")) {
        int persist = 0;
#ifdef RESPECT_STORAGE
        persist = offer == ACCEPTED;
#endif
        int ok = install(result, SLOT_COUNT, persist, args);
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
