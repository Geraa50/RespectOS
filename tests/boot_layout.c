#include <stdio.h>
#include "filesystem/layout.h"

int main(void)
{
    printf("%u %u %u\n", (unsigned)BOOT_OFFSET, (unsigned)BOOT_LIMIT,
           (unsigned)FLASH_SECTOR_BYTES);
    return 0;
}
