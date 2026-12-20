#pragma once
#include <stdint.h>

struct terminal {
    char line[128];
    unsigned length, rejected, cr;
    void (*write)(const char *);
    void (*info)(void);
};

void terminal_feed(struct terminal *t, uint8_t c);
