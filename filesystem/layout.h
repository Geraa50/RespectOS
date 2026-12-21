#pragma once
#include <stdint.h>

enum {
    FLASH_BYTES = 0x800000,
    BOOT_OFFSET = 0x000000,
    BOOT_LIMIT = 0x100000,
    STORE_OFFSET = 0x100000,
    STORE_BYTES = 0x700000,
    FLASH_SECTOR_BYTES = 0x1000
};

_Static_assert(BOOT_OFFSET % FLASH_SECTOR_BYTES == 0, "boot alignment");
_Static_assert(BOOT_LIMIT % FLASH_SECTOR_BYTES == 0, "boot limit alignment");
_Static_assert(STORE_OFFSET % FLASH_SECTOR_BYTES == 0, "store alignment");
_Static_assert(STORE_OFFSET + STORE_BYTES == FLASH_BYTES, "flash layout size");
_Static_assert(BOOT_LIMIT <= STORE_OFFSET, "flash partitions overlap");
