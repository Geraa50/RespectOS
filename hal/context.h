#pragma once
#include <stddef.h>
#include <stdint.h>

const char *cpu_platform(void);
uint32_t cpu_hz(void);
uint32_t cpu_cycles(void);

void *cpu_context(void *stack, size_t size, void (*entry)(void));
_Noreturn void cpu_start(void *frame);
_Noreturn void cpu_shutdown(int reboot);
void *kernel_tick(void *frame);
