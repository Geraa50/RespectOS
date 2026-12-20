#pragma once
#include <stdint.h>

enum { SCREEN_W = 240, SCREEN_H = 135 };
struct mono_frame { uint8_t rows[SCREEN_H][SCREEN_W / 8]; };

int display_init(void);
void display_present(const struct mono_frame *frame);
struct ink { uint16_t text, background; };
typedef void (*row_writer)(unsigned, unsigned, const uint8_t (*)[SCREEN_W / 8], struct ink);
void display_rows(unsigned y, unsigned count, const uint8_t rows[][SCREEN_W / 8], struct ink colors);
