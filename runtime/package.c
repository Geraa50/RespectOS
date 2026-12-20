#include <string.h>
#include "sha256.h"
#include "package.h"

extern const uint8_t profile_start[], profile_end[];
static uint8_t staging[4096], installed[4096];
static unsigned received, active;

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

static int run(const uint8_t *code, unsigned n, unsigned value, struct frame_result *result)
{
    const char *error = vm_run(code, n, value, result);
    unsigned remaining = vm_cleanup();
    return !error && !remaining;
}

static int install(struct frame_result *result)
{
    unsigned size = received ? received - 1 : 0;
    received = 0;
    if (size < 52 || memcmp(staging, "HYPE\1\0\0\0", 8) || word(staging + 16)) return 0;
    unsigned m = word(staging + 8), n = word(staging + 12);
    if (m != (uintptr_t)profile_end - (uintptr_t)profile_start || m >= size - 52 ||
        n != size - 52 - m || memcmp(staging + 52, profile_start, m)) return 0;
    SHA256_CTX ctx;
    uint8_t digest[32];
    sha256_init(&ctx);
    sha256_update(&ctx, staging, 20);
    sha256_update(&ctx, staging + 52, size - 52);
    sha256_final(&ctx, digest);
    if (memcmp(staging + 20, digest, 32)) return 0;
    const uint8_t *code = staging + 52 + m;
    if (!run(code, n, 0, result)) return 0;
    memcpy(installed, code, n);
    active = n;
    return 1;
}

int package_command(const char *cmd, const char *args, struct frame_result *result)
{
    if (!strcmp(cmd, "begin") && !*args) { received = 1; return 1; }
    if (!strcmp(cmd, "chunk")) return append(args);
    if (!strcmp(cmd, "install") && !*args) return install(result);
    if (strcmp(cmd, "run") || !active || !*args) return 0;
    unsigned value = 0;
    while (*args) {
        if (*args < '0' || *args > '9') return 0;
        value = value * 10 + *args++ - '0';
        if (value > 65535) return 0;
    }
    return run(installed, active, value, result) ? 2 : 0;
}
