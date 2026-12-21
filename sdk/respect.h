#pragma once
#include <stdint.h>

__attribute__((import_module("respect"), import_name("os_clear")))
int32_t os_clear(uint32_t rgb565);

__attribute__((import_module("respect"), import_name("os_present")))
int32_t os_present(void);

__attribute__((import_module("respect"), import_name("os_grid")))
int32_t os_grid(const uint8_t *cells);

int32_t app_start(void);
int32_t app_event(uint32_t type, int32_t value);
void app_stop(void);
