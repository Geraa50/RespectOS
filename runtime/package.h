#pragma once
#include "vm.h"

void vm_init(void);
unsigned vm_cleanup(void);
int package_command(const char *cmd, const char *args, struct frame_result *result);
