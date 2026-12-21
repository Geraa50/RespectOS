#pragma once
#include "vm.h"

void vm_init(void);
struct vm_usage {
    unsigned capacity, live, blocks, peak, available, largest, reclaimed;
};
struct vm_usage vm_usage(void);
int game_open(struct grid_frame *grid);
int game_close(void);
int calculate(unsigned op, unsigned operands, int32_t *answer);
unsigned vm_cleanup(void);
int package_command(const char *cmd, const char *args, struct frame_result *result);
