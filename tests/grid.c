#include <assert.h>
#include <string.h>
#include "graphics/grid.h"
#include "graphics/console.h"

static struct mono_frame screen;
static unsigned writes[SCREEN_H];
static unsigned calls;

static const uint8_t sprites[][8] = {
    {0}, {0,60,126,126,126,126,60,0}, {60,126,219,219,255,255,126,60},
    {16,8,54,127,127,127,54,0}, {129,66,36,24,24,36,66,129},
    {0,0,126,126,126,126,0,0}, {0,0,0,24,24,0,0,0}
};

static void capture(unsigned y, unsigned count, const uint8_t rows[][SCREEN_W / 8], struct ink colors)
{
    assert(y + count <= SCREEN_H);
    assert(y >= SCREEN_TITLE_H);
    assert(colors.text == 0xffff && colors.background == 0);
    calls++;
    for (unsigned i = 0; i < count; ++i) {
        writes[y + i]++;
        memcpy(screen.rows[y + i], rows[i], SCREEN_W / 8);
    }
}

static void band(unsigned grid_y, unsigned *y0, unsigned *count)
{
    unsigned available = SCREEN_H - SCREEN_TITLE_H;
    *y0 = SCREEN_TITLE_H + grid_y * available / GRID_H;
    *count = SCREEN_TITLE_H + (grid_y + 1) * available / GRID_H - *y0;
}

static void expect_cell(unsigned grid_y, unsigned grid_x, unsigned cell)
{
    unsigned y0, count;
    band(grid_y, &y0, &count);
    for (unsigned j = 0; j < count; ++j)
        assert(screen.rows[y0 + j][grid_x] == sprites[cell][j * 8 / count]);
}

int main(void)
{
    struct grid_frame frame;
    memset(&frame, 0, sizeof frame);
    for (unsigned x = 0; x < GRID_W; ++x)
        frame.cells[15][x] = (x % 4) + 1;
    frame.cells[14][5] = 2;

    memset(&screen, 0xff, sizeof screen);
    grid_render(capture, &frame, 1);

    assert(calls == GRID_H);
    for (unsigned y = 0; y < SCREEN_TITLE_H; ++y) {
        assert(writes[y] == 0);
        for (unsigned i = 0; i < SCREEN_W / 8; ++i)
            assert(screen.rows[y][i] == 0xff);
    }
    for (unsigned y = SCREEN_TITLE_H; y < SCREEN_H; ++y)
        assert(writes[y] == 1);
    expect_cell(14, 5, 2);
    for (unsigned x = 0; x < GRID_W; ++x)
        expect_cell(15, x, frame.cells[15][x]);

    frame.cells[14][5] = 0;
    frame.cells[0][5] = 2;
    frame.serial++;
    memset(writes, 0, sizeof writes);
    calls = 0;
    grid_render(capture, &frame, 0);

    assert(calls == 2);
    unsigned new_y, new_count, old_y, old_count;
    band(0, &new_y, &new_count);
    band(14, &old_y, &old_count);
    for (unsigned y = 15; y < SCREEN_H; ++y) {
        int changed = (y >= new_y && y < new_y + new_count) ||
                      (y >= old_y && y < old_y + old_count);
        assert(writes[y] == (changed ? 1u : 0u));
    }
    for (unsigned j = 0; j < old_count; ++j)
        assert(screen.rows[old_y + j][5] == 0);
    expect_cell(0, 5, 2);
    for (unsigned x = 0; x < GRID_W; ++x)
        if (x != 5) expect_cell(0, x, 0);
    for (unsigned x = 0; x < GRID_W; ++x)
        expect_cell(15, x, frame.cells[15][x]);

    memset(writes, 0, sizeof writes);
    calls = 0;
    grid_render(capture, &frame, 0);
    assert(calls == 0);
    for (unsigned y = 0; y < SCREEN_H; ++y)
        assert(writes[y] == 0);
    return 0;
}
