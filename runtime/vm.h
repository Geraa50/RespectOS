#pragma once
#include <stdint.h>

struct frame_result { unsigned count, color; int32_t answer; };
enum { GRID_W = 30, GRID_H = 16 };
struct grid_frame { uint8_t cells[GRID_H][GRID_W]; unsigned serial; };
int vm_play(const uint8_t *code, unsigned length, struct grid_frame *grid);
int vm_step(unsigned type, unsigned value);
int vm_close(void);
const char *vm_event(const uint8_t *code, unsigned length, unsigned type,
                     unsigned value, struct frame_result *frames);
const char *vm_run(const uint8_t *code, unsigned length, unsigned value,
                   struct frame_result *frames);
