#include "package_storage.h"

#ifdef RESPECT_STORAGE

#include "hal/storage.h"

static int storage_ready;

int kernel_package_storage_init(void)
{
    const struct flash *storage = board_storage();
    int persistent = storage && storage->ops && storage->ops->read &&
        storage->ops->write && storage->ops->erase;

    storage_ready = storage && storage->ops && storage->ops->read;
    package_storage(storage_ready ? storage : NULL);
    return persistent;
}

int kernel_package_command(const char *command, const char *arguments,
                           struct frame_result *result)
{
    if (!command || !arguments || !result) return 0;
    return package_command(command, arguments, result);
}

int kernel_package_restore(enum slot slot)
{
    return storage_ready && package_restore(slot);
}

#endif
