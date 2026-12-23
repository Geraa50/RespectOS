#pragma once

#include "runtime/package.h"

#ifdef RESPECT_STORAGE

/* Mounts the board HAL. Returns 1 only when package persistence is available. */
int kernel_package_storage_init(void);
int kernel_package_command(const char *command, const char *arguments,
                           struct frame_result *result);
int kernel_package_restore(enum slot slot);

#endif
