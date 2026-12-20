#pragma once
#include "hal/display.h"

typedef void (*row_writer)(unsigned, unsigned, const uint8_t (*)[SCREEN_W / 8]);
void screen_start(row_writer send);
void screen_mode(unsigned menu, unsigned russian);
void screen_command(const char *text);
void screen_output(const char *text);
void screen_flush(const char *input, unsigned length);
