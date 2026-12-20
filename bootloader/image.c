#include "image.h"

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int decode_image(const uint8_t *data, size_t length, uint32_t base,
                 uint32_t end, struct image *out)
{
    if (length < HEADER_SIZE || le32(data) != 0x314b5352u) return 0;
    uint32_t load = le32(data + 4), entry = le32(data + 8), size = le32(data + 12);
    if ((load | entry | size) & 3u || !size || size != length - HEADER_SIZE ||
        load < base || load >= end || size > end - load ||
        entry < load || entry - load >= size) return 0;

    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < length; ++i) {
        if (i >= 16 && i < HEADER_SIZE) continue;
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    if (~crc != le32(data + 16)) return 0;
    *out = (struct image){load, entry, size};
    return 1;
}
