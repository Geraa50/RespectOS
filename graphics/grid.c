#include "grid.h"
#include "console.h"
#include <string.h>

void grid_render(row_writer send, const struct grid_frame *frame, int first_frame)
{
    static uint8_t previous_grid[GRID_H][GRID_W];
    static const uint8_t sprites[][8] = {
        {0}, {0,60,126,126,126,126,60,0}, {60,126,219,219,255,255,126,60},
        {16,8,54,127,127,127,54,0}, {129,66,36,24,24,36,66,129},
        {0,0,126,126,126,126,0,0}, {0,0,0,24,24,0,0,0}
    };
    uint8_t rows[8][GRID_W] = {0};
    struct ink ink = {0xffff, 0};
    unsigned available = SCREEN_H - SCREEN_TITLE_H;
    for (unsigned y = 0; y < GRID_H; ++y) {
        if (!first_frame && !memcmp(previous_grid[y], frame->cells[y], GRID_W)) continue;
        unsigned y0 = SCREEN_TITLE_H + y * available / GRID_H;
        unsigned y1 = SCREEN_TITLE_H + (y + 1) * available / GRID_H;
        unsigned height = y1 - y0;
        for (unsigned x = 0; x < GRID_W; ++x) {
            unsigned cell = frame->cells[y][x];
            if (cell >= sizeof sprites / sizeof sprites[0]) cell = 0;
            for (unsigned j = 0; j < height; ++j)
                rows[j][x] = sprites[cell][j * 8 / height];
        }
        send(y0, height, rows, ink);
        memcpy(previous_grid[y], frame->cells[y], GRID_W);
    }
}
