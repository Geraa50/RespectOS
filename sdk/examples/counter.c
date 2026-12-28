#include "respect.h"

static int32_t count;

static int32_t draw(void)
{
    os_clear(0x0015);
    os_text(0, "Counter", 7);
    os_number(1, count);
    os_text(2, "+ - r | q exit", 14);
    return os_present();
}

int32_t app_start(void)
{
    count = 0;
    return draw();
}

int32_t app_event(uint32_t type, int32_t value)
{
    if (type != 1) return 0;
    if (value == '+' && count < INT32_MAX) ++count;
    else if (value == '-' && count > INT32_MIN) --count;
    else if (value == 'r') count = 0;
    else return 0;
    return draw();
}

void app_stop(void) {}
