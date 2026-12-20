#pragma once

#include <stdint.h>
#include "display.h"

struct early_console {
    void (*entered)(void);
    void (*sample)(uint32_t switches, uint32_t first, uint32_t second);
    void (*memory)(uint32_t cycles, uint32_t peak, uint32_t remaining, uint32_t largest);
    int (*splash)(void);
    int (*read_byte)(void);
    void (*write_text)(const char *);
    void (*rows)(unsigned, unsigned, const uint8_t (*)[SCREEN_W / 8]);
    unsigned (*buttons)(void);
};
void buttons_init(void);
unsigned buttons_read(void);
int early_getc(void);
void early_puts(const char *text);
