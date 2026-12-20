#pragma once
#include <stddef.h>

void *cpu_context(void *stack, size_t size, void (*entry)(void));
_Noreturn void cpu_start(void *frame);
void *kernel_tick(void *frame);
