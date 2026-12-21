#include "flash.h"
#include "layout.h"

static int range(const struct flash *flash, uint32_t offset, size_t size,
                 uint32_t *physical)
{
    if (!flash || !flash->ops || flash->region.offset > FLASH_BYTES ||
        flash->region.size > FLASH_BYTES - flash->region.offset ||
        offset > flash->region.size || size > flash->region.size - offset)
        return 0;

    *physical = flash->region.offset + offset;
    return 1;
}

static int store_range(uint32_t physical, size_t size)
{
    return physical >= STORE_OFFSET && physical <= STORE_OFFSET + STORE_BYTES &&
        size <= STORE_OFFSET + STORE_BYTES - physical;
}

int flash_read(const struct flash *flash, uint32_t offset, void *out, size_t size)
{
    uint32_t physical;

    if (!range(flash, offset, size, &physical) || !flash->ops->read || (!out && size))
        return 0;
    return flash->ops->read(flash->context, physical, out, size);
}

int flash_write(const struct flash *flash, uint32_t offset, const void *data, size_t size)
{
    uint32_t physical;

    if (!range(flash, offset, size, &physical) || !flash->ops->write ||
        !store_range(physical, size) || (!data && size))
        return 0;
    return flash->ops->write(flash->context, physical, data, size);
}

int flash_erase(const struct flash *flash, uint32_t offset, size_t size)
{
    uint32_t physical;

    if (!range(flash, offset, size, &physical) || !flash->ops->erase ||
        !store_range(physical, size) || flash->region.erase_size != FLASH_SECTOR_BYTES ||
        physical % FLASH_SECTOR_BYTES || size % FLASH_SECTOR_BYTES)
        return 0;
    return flash->ops->erase(flash->context, physical, size);
}
