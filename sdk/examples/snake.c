#include "respect.h"

#ifndef START_X
#define START_X 8
#endif

enum { WIDTH = 30, HEIGHT = 15, CAPACITY = WIDTH * HEIGHT };
static uint8_t cells[CAPACITY + WIDTH];
static uint16_t body[CAPACITY];
static unsigned length, food, direction, next, frozen, random_state;

static int occupied(unsigned pos, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) if (body[i] == pos) return 1;
    return 0;
}

static int draw(void)
{
    for (unsigned i = 0; i < CAPACITY; ++i) cells[i] = 0;
    for (unsigned i = 1; i < length; ++i) cells[body[i]] = 1;
    cells[body[0]] = frozen ? 4 : 2;
    if (length < CAPACITY) cells[food] = 3;
    for (unsigned i = 0; i < WIDTH; ++i)
        cells[CAPACITY + i] = frozen ? 4 : (i < length - 3 ? 5 : 6);
    return os_grid(cells);
}

int32_t app_start(void)
{
    length = 3;
    body[0] = 7 * WIDTH + START_X;
    body[1] = body[0] - 1;
    body[2] = body[0] - 2;
    food = body[0] + 4;
    direction = next = frozen = 0;
    random_state = 271;
    return draw();
}

int32_t app_event(uint32_t type, int32_t value)
{
    if (type == 3 && value == 'r') return app_start();
    if (frozen) return 0;
    if (type == 3) {
        if (value == 'a') next = (direction + 3) % 4;
        if (value == 'd') next = (direction + 1) % 4;
        return 0;
    }
    if (type != 2) return -1;
    direction = next;
    unsigned x = body[0] % WIDTH, y = body[0] / WIDTH;
    if (direction == 0) x = (x + 1) % WIDTH;
    if (direction == 1) y = (y + 1) % HEIGHT;
    if (direction == 2) x = (x + WIDTH - 1) % WIDTH;
    if (direction == 3) y = (y + HEIGHT - 1) % HEIGHT;
    unsigned pos = y * WIDTH + x;
    int grow = pos == food;
    if (occupied(pos, length - !grow)) { frozen = 1; return draw(); }
    if (grow) ++length;
    for (unsigned i = length - 1; i; --i) body[i] = body[i-1];
    body[0] = pos;
    if (length == CAPACITY) frozen = 1;
    else if (grow) {
        random_state = random_state * 1664525u + 1013904223u;
        food = random_state % CAPACITY;
        while (occupied(food, length)) food = (food + 1) % CAPACITY;
    }
    return draw();
}

void app_stop(void) { frozen = 1; }
