#include "respect.h"

static int active;

static int32_t paint(uint32_t color)
{
    int32_t error = os_clear(color);
    return error ? error : os_present();
}

int32_t app_start(void)
{
    int32_t result = paint(0);
    active = result == 0;
    return result;
}

int32_t app_event(uint32_t type, int32_t value)
{
    if (!active || type != 1 || (uint32_t)value > 0xffff) return -1;
    return paint(value);
}

void app_stop(void)
{
    active = 0;
}
