#include "splash.h"

static const uint8_t glyphs[26][7] = {
    ['A'-'A'] = {14,17,17,31,17,17,17},
    ['B'-'A'] = {30,17,17,30,17,17,30},
    ['C'-'A'] = {15,16,16,16,16,16,15},
    ['E'-'A'] = {31,16,16,30,16,16,31},
    ['M'-'A'] = {17,27,21,21,17,17,17},
    ['O'-'A'] = {14,17,17,17,17,17,14},
    ['P'-'A'] = {30,17,17,30,16,16,16},
    ['R'-'A'] = {30,17,17,30,20,18,17},
    ['S'-'A'] = {15,16,16,14,1,1,30},
    ['T'-'A'] = {31,4,4,4,4,4,4},
};

static void rect(struct mono_frame *f, int x, int y, int w, int h)
{
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i)
            f->rows[j][i / 8] ^= 1u << (i % 8);
}

static void text(struct mono_frame *f, int x, int y, const char *s, int scale)
{
    for (; *s; ++s, x += 6 * scale) {
        if (*s == ' ') continue;
        const uint8_t *rows = glyphs[*s - 'A'];
        for (int j = 0; j < 7; ++j)
            for (int i = 0; i < 5; ++i)
                if (rows[j] & (16 >> i))
                    rect(f, x + i * scale, y + j * scale, scale, scale);
    }
}

void splash_render(struct mono_frame *f)
{
    for (int y = 0; y < SCREEN_H; ++y)
        for (int x = 0; x < SCREEN_W / 8; ++x) f->rows[y][x] = 0;
    rect(f, 0, 0, SCREEN_W, SCREEN_H);
    rect(f, 1, 1, SCREEN_W - 2, SCREEN_H - 2);
    for (int corner = 0; corner < 4; ++corner)
        for (int n = 0; n <= corner; ++n)
            rect(f, corner & 1 ? 231 - 6*n : 6 + 6*n, corner < 2 ? 6 : 122, 3, 7);
    text(f, 10, 43, "RESPECT", 4);
    rect(f, 178, 37, 56, 40);
    text(f, 184, 43, "OS", 4);
    text(f, 73, 92, "RAM BOOT", 2);
}
