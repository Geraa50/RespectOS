#pragma once
#include "vm.h"

void vm_init(void);
int game_open(struct grid_frame *grid);
int game_close(void);
int calculate(unsigned op, unsigned operands, int32_t *answer);
unsigned vm_cleanup(void);
int package_command(const char *cmd, const char *args, struct frame_result *result);
