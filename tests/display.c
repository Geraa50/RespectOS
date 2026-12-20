#include <assert.h>
#include <string.h>
#include "graphics/splash.h"

static struct mono_frame f;

static int pixel(int x, int y)
{
    return (f.rows[y][x / 8] >> (x % 8)) & 1;
}

int main(void)
{
    memset(&f, 0xff, sizeof f);
    splash_render(&f);
    for (int x = 0; x < 240; ++x) assert(pixel(x, 0) && pixel(x, 134));
    for (int y = 0; y < 135; ++y) assert(pixel(0, y) && pixel(239, y));
    for (int corner = 0; corner < 4; ++corner) {
        int lit = 0;
        for (int x = 2; x < 35; ++x)
            lit += pixel(corner & 1 ? 239 - x : x, corner < 2 ? 9 : 125);
        assert(lit == 3 * (corner + 1));
    }
    assert(pixel(10, 43) && !pixel(10, 42));
    assert(pixel(178, 37) && !pixel(189, 43));
}
