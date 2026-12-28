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
    row_writer rows;
    unsigned (*buttons)(void);
#ifdef RESPECT_STUDIO_S01
    unsigned (*write_packet)(const char *, unsigned);
#endif
};
void buttons_init(void);
unsigned buttons_read(void);
int early_getc(void);
void early_puts(const char *text);
#ifdef RESPECT_STUDIO_S01
unsigned early_usb_packet(const char *, unsigned);
#endif
