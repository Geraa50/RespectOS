#pragma once
#include <stdint.h>

__attribute__((import_module("respect"), import_name("os_clear")))
int32_t os_clear(uint32_t rgb565);

__attribute__((import_module("respect"), import_name("os_present")))
int32_t os_present(void);

__attribute__((import_module("respect"), import_name("os_text")))
int32_t os_text(uint32_t row, const char *ptr, uint32_t len);

__attribute__((import_module("respect"), import_name("os_number")))
int32_t os_number(uint32_t row, int32_t value);

int32_t app_start(void);
int32_t app_event(uint32_t type, int32_t value);
void app_stop(void);
