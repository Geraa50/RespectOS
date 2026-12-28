#pragma once
#include "studio.h"

__attribute__((import_module("respect"), import_name("os_grid")))
int32_t os_grid(const uint8_t *cells);
