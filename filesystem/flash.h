#pragma once
#include <stddef.h>
#include <stdint.h>

struct flash_region {
    uint32_t offset;
    uint32_t size;
    uint32_t erase_size;
};

struct flash_ops {
    int (*read)(void *context, uint32_t offset, void *out, size_t size);
    int (*write)(void *context, uint32_t offset, const void *data, size_t size);
    int (*erase)(void *context, uint32_t offset, size_t size);
};

struct flash {
    const struct flash_ops *ops;
    void *context;
    struct flash_region region;
};

int flash_read(const struct flash *flash, uint32_t offset, void *out, size_t size);
int flash_write(const struct flash *flash, uint32_t offset, const void *data, size_t size);
int flash_erase(const struct flash *flash, uint32_t offset, size_t size);
