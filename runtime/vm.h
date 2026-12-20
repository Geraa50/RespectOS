#pragma once
#include <stdint.h>

struct frame_result { unsigned count, color; int32_t answer; };
const char *vm_event(const uint8_t *code, unsigned length, unsigned type,
                     unsigned value, struct frame_result *frames);
const char *vm_run(const uint8_t *code, unsigned length, unsigned value,
                   struct frame_result *frames);
