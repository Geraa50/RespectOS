#pragma once
#include <stddef.h>
#include <stdint.h>

enum { HEADER_SIZE = 20 };
struct image {
    uint32_t load, entry, size;
};

int decode_image(const uint8_t *data, size_t length, uint32_t base,
                 uint32_t end, struct image *out);
