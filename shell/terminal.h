#pragma once
#include <stdint.h>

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
};

void terminal_feed(struct terminal *t, uint8_t c);
