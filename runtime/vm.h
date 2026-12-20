#pragma once
#include <stdint.h>

struct frame_result { unsigned count, color; };
const char *vm_run(const uint8_t *code, unsigned length, unsigned value,
                   struct frame_result *frames);
