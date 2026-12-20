#pragma once

#include <stdint.h>

struct early_console {
    void (*entered)(void);
    void (*sample)(uint32_t switches, uint32_t first, uint32_t second);
    void (*memory)(uint32_t cycles, uint32_t peak, uint32_t remaining, uint32_t largest);
    void (*splash)(void);
    int (*read_byte)(void);
    void (*write_text)(const char *);
};
int early_getc(void);
void early_puts(const char *text);
