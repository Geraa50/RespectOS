#pragma once
#include <stdint.h>

enum { TERMINAL_GAME_UNHANDLED, TERMINAL_GAME_HANDLED, TERMINAL_GAME_STARTED };

struct terminal {
    char line[128];
    unsigned length, rejected, cr;
    void (*write)(const char *);
    void (*info)(unsigned page);
    void (*submitted)(const char *);
    void (*prompt)(const char *);
    void (*color)(unsigned index);
    void (*shutdown)(int reboot);
    void (*package)(const char *, const char *);
    int (*calculate)(unsigned, unsigned, int32_t *);
    int (*game)(const char *);
#ifdef RESPECT_STUDIO_S01
    int (*studio)(void *, const char *cmd, const char *args, int slash);
    void *studio_ctx;
#endif
};

void terminal_feed(struct terminal *t, uint8_t c);
