#pragma once

#include <stdint.h>

struct early_console {
    void (*entered)(void);
    void (*sample)(uint32_t switches, uint32_t first, uint32_t second);
};
void early_puts(const char *text);
