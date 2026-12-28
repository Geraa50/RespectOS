#include "console.h"

enum { COLS = 38, LINES = 10, HEIGHT = 10 };
static row_writer writer;
static uint8_t history[LINES][COLS];
static unsigned row, col, dirty;
static unsigned in_menu, layout_ru;
static unsigned color_index;
static const struct ink palette[16] = {
    {0x0000, 0xffff}, {0x0015, 0xffff}, {0x0540, 0}, {0x0555, 0},
    {0xa800, 0xffff}, {0xa815, 0xffff}, {0xaaa0, 0}, {0xad55, 0},
    {0x52aa, 0xffff}, {0x529f, 0xffff}, {0x57ea, 0}, {0x57ff, 0},
    {0xfaaa, 0}, {0xfabf, 0}, {0xffea, 0}, {0xffff, 0}
};

/* Five columns per glyph, low bit at the top. */
static const uint8_t font[][5] = {
    ['!']={0,0,95}, ['"']={0,7,0,7}, ['#']={20,127,20,127,20},
    ['$']={36,42,127,42,18}, ['%']={35,19,8,100,98}, ['&']={54,73,85,34,80},
    ['\'']={0,0,7}, ['(']={0,28,34,65}, [')']={0,65,34,28}, ['*']={20,8,62,8,20},
    ['+']={8,8,62,8,8}, [',']={0,64,32}, ['-']={8,8,8,8,8}, ['.']={0,96,96},
    ['/']={32,16,8,4,2}, ['0']={62,81,73,69,62}, {66,66,127,64,64},
    {98,81,73,73,70}, {34,65,73,73,54}, {24,20,18,127,16}, {39,69,69,69,57},
    {62,73,73,73,50}, {1,113,9,5,3}, {54,73,73,73,54}, {38,73,73,73,62},
    [':']={0,0,54}, [';']={0,64,54}, ['<']={8,20,34,65}, ['=']={20,20,20,20,20},
    ['>']={65,34,20,8}, ['?']={2,1,81,9,6}, ['@']={62,65,93,85,30},
    ['A']={126,9,9,9,126}, {127,73,73,73,54}, {62,65,65,65,34}, {127,65,65,34,28},
    {127,73,73,73,65}, {127,9,9,9,1}, {62,65,73,73,122}, {127,8,8,8,127},
    {0,65,127,65}, {32,64,65,63,1}, {127,8,20,34,65}, {127,64,64,64,64},
    {127,2,12,2,127}, {127,4,8,16,127}, {62,65,65,65,62}, {127,9,9,9,6},
    {62,65,81,33,94}, {127,9,25,41,70}, {38,73,73,73,50}, {1,1,127,1,1},
    {63,64,64,64,63}, {31,32,64,32,31}, {127,32,24,32,127}, {99,20,8,20,99},
    {3,4,120,4,3}, {97,81,73,69,67}, ['[']={0,127,65,65}, ['\\']={2,4,8,16,32},
    [']']={0,65,65,127}, ['^']={4,2,1,2,4}, ['_']={64,64,64,64,64}, ['`']={0,1,2},
    ['a']={32,84,84,84,120}, {127,72,68,68,56}, {56,68,68,68,40}, {56,68,68,72,127},
    {56,84,84,84,24}, {8,126,9,1,2}, {12,82,82,82,62}, {127,8,4,4,120},
    {0,68,125,64}, {32,64,68,61}, {127,16,40,68}, {0,65,127,64}, {124,4,24,4,120},
    {124,8,4,4,120}, {56,68,68,68,56}, {124,20,20,20,8}, {8,20,20,24,124},
    {124,8,4,4,8}, {72,84,84,84,32}, {4,63,68,64,32}, {60,64,64,32,124},
    {28,32,64,32,28}, {60,64,48,64,60}, {68,40,16,40,68}, {12,80,80,80,60},
    {68,100,84,76,68}, ['{']={8,54,65}, ['|']={0,0,127}, ['}']={65,54,8}, ['~']={8,4,8,16,8},
    /* U+0410..U+044F, then Ё and ё. */
    [128]={126,9,9,9,126}, {127,73,73,73,49}, {127,73,73,73,54}, {127,1,1,1,1},
    {96,63,33,63,96}, {127,73,73,73,65}, {119,8,127,8,119}, {34,65,73,73,54},
    {127,16,8,4,127}, {124,33,18,9,124}, {127,8,20,34,65}, {64,62,1,1,127},
    {127,2,12,2,127}, {127,8,8,8,127}, {62,65,65,65,62}, {127,1,1,1,127},
    {127,9,9,9,6}, {62,65,65,65,34}, {1,1,127,1,1}, {7,72,72,72,63},
    {28,34,127,34,28}, {99,20,8,20,99}, {63,32,32,63,96}, {7,8,8,8,127},
    {127,64,127,64,127}, {63,32,63,32,127}, {1,127,72,72,48}, {127,72,48,0,127},
    {127,72,72,72,48}, {34,65,73,73,62}, {127,8,62,65,62}, {70,41,25,9,127},
    {32,84,84,84,120}, {60,74,74,73,49}, {124,84,84,84,40}, {124,4,4,4,4},
    {96,60,36,60,96}, {56,84,84,84,24}, {108,16,124,16,108}, {40,68,84,84,40},
    {124,32,16,8,124}, {124,33,18,9,124}, {124,16,40,68}, {64,56,4,4,124},
    {124,8,16,8,124}, {124,16,16,16,124}, {56,68,68,68,56}, {124,4,4,4,124},
    {124,20,20,20,8}, {56,68,68,68,40}, {4,4,124,4,4}, {12,80,80,80,60},
    {24,36,126,36,24}, {68,40,16,40,68}, {60,32,32,60,96}, {12,16,16,16,124},
    {124,64,124,64,124}, {60,32,60,32,124}, {4,124,80,80,32}, {124,80,32,0,124},
    {124,80,80,80,32}, {40,68,84,84,56}, {124,16,56,68,56}, {72,52,20,20,124},
    {124,85,84,85,68}, {56,85,84,85,24}
};

static uint8_t glyph(const uint8_t **text, const uint8_t *end)
{
    unsigned c = *(*text)++;
    if (c < 128) return c;
    unsigned n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    unsigned code = c & (63u >> n);
    while (n--) {
        if (*text == end || (**text & 0xc0) != 0x80) return '?';
        code = code * 64 + (*(*text)++ & 63);
    }
    if (code >= 0x410 && code <= 0x44f) return code - 0x410 + 128;
    return code == 0x401 ? 192 : code == 0x451 ? 193 : '?';
}

static void paint_ink(unsigned y, const uint8_t *chars, unsigned height, int inverse, struct ink ink)
{
    uint8_t pixels[20][SCREEN_W / 8];
    for (unsigned j = 0; j < height; ++j)
        for (unsigned i = 0; i < SCREEN_W / 8; ++i) pixels[j][i] = inverse ? 255 : 0;
    for (unsigned i = 0; i < COLS; ++i) {
        for (unsigned k = 0; k < 5; ++k) {
            unsigned x = 6 + 6 * i + k;
            uint8_t bits = font[chars[i]][k];
            for (unsigned j = 0; j < 7; ++j)
                if (bits & (1u << j)) pixels[(height-7)/2+j][x/8] ^= 1u << (x%8);
        }
    }
    writer(y, height, pixels, ink);
}

static void paint(unsigned y, const uint8_t *chars, unsigned height, int inverse)
{
    paint_ink(y, chars, height, inverse, palette[color_index]);
}

void screen_studio(const struct studio_frame *frame)
{
    if (!writer) return;
    unsigned c = frame->color;
    unsigned light = 299 * (c >> 11) * 2 + 587 * ((c >> 5) & 63) + 114 * (c & 31) * 2;
    struct ink ink = {.background = c, .text = light >= 31500 ? 0 : 0xffff};
    for (unsigned i = 0; i < STUDIO_ROWS; ++i) {
        uint8_t line[COLS] = {0};
        for (unsigned j = 0; j < STUDIO_COLS && frame->rows[i][j]; ++j)
            line[j] = frame->rows[i][j];
        paint_ink(i * 16, line, 16, 0, ink);
    }
    static const uint8_t blank[COLS];
    paint_ink(STUDIO_ROWS * 16, blank, SCREEN_H - STUDIO_ROWS * 16, 0, ink);
}

static void clear(void)
{
    row = col = 0;
    for (unsigned j = 0; j < LINES; ++j)
        for (unsigned i = 0; i < COLS; ++i) history[j][i] = 0;
    dirty = (1u << LINES) - 1;
}

static void paint_title(void)
{
    static const uint8_t titles[][COLS+1] = {
        "RespectOS               EN   USB | RAM",
        "RespectOS               RU   USB | RAM"
    };
    paint(0, titles[layout_ru], SCREEN_TITLE_H, 1);
}

static void paint_menu(void)
{
    static const uint8_t options[LINES][COLS+1] = {
        [1] = "  SYSTEM MENU",
#ifdef RESPECT_STORAGE
        [3] = "  A          calc 6+7 and 7^2",
        [5] = "  B          Snake",
        [6] = "  In game: A/B turns, hold A exit",
#else
        [3] = "  B          Switch EN / RU",
        [5] = "  A          Back to terminal",
        [6] = "  Esc        Back to terminal",
#endif
        [8] = "  USB: Ctrl+G menu, Ctrl+K layout"
    };
    static const uint8_t footer[COLS+1] = "  Hold A to return to terminal";
    for (unsigned i = 0; i < LINES; ++i)
        paint(SCREEN_TITLE_H + i * HEIGHT, options[i], HEIGHT, 0);
    paint(SCREEN_TITLE_H + LINES * HEIGHT, footer, 20, 1);
}

void screen_color(unsigned index)
{
    if (index >= 16 || !writer) return;
    color_index = index;
    dirty = (1u << LINES) - 1;
    paint_title();
    if (in_menu) paint_menu();
}

void screen_mode(unsigned menu, unsigned russian)
{
    layout_ru = !!russian;
    paint_title();
    if (menu && !in_menu) paint_menu();
    if (!menu && in_menu) dirty = (1u << LINES) - 1;
    in_menu = menu;
}

void screen_restore(void)
{
    dirty = (1u << LINES) - 1;
    paint_title();
}

#ifdef RESPECT_STUDIO_S01
void screen_pair_code(const char *code)
{
    uint8_t line[COLS] = "Studio code: ";
    for (unsigned i = 0; i < 6; ++i) line[13 + i] = code[i];
    static const uint8_t confirm[COLS] = "Compare code, then CardKB2 Enter";
    paint(SCREEN_TITLE_H, line, HEIGHT, 1);
    paint(SCREEN_TITLE_H + HEIGHT, confirm, HEIGHT, 1);
}
#endif

void screen_start(row_writer send)
{
    writer = send;
    color_index = 15;
    clear();
    screen_mode(0, 0);
}

static void newline(void)
{
    col = 0;
    if (++row < LINES) return;
    --row;
    for (unsigned j = 0; j < row; ++j)
        for (unsigned i = 0; i < COLS; ++i) history[j][i] = history[j+1][i];
    for (unsigned i = 0; i < COLS; ++i) history[row][i] = 0;
    dirty = (1u << LINES) - 1;
}

void screen_output(const char *text)
{
    const uint8_t *p = (const uint8_t *)text;
    if (*p == 27) { clear(); return; }
    while (*p) {
        uint8_t c = glyph(&p, 0);
        if (c == '\r') continue;
        if (c == '\n') { newline(); continue; }
        if (col == COLS) newline();
        history[row][col++] = c;
        dirty |= 1u << row;
    }
}

void screen_command(const char *text)
{
    screen_output("> ");
    screen_output(text);
    newline();
}

void screen_flush(const char *input, unsigned length)
{
    if (in_menu) return;
    for (unsigned i = 0; i < LINES; ++i)
        if (dirty & (1u << i)) paint(SCREEN_TITLE_H + i * HEIGHT, history[i], HEIGHT, 0);
    dirty = 0;
    uint8_t prompt[COLS];
    prompt[0] = '>';
    prompt[1] = ' ';
    const uint8_t *end = (const uint8_t *)input + length, *p = end;
    unsigned left = COLS - 3;
    while (p > (const uint8_t *)input && left) {
        if ((*--p & 0xc0) != 0x80) --left;
    }
    unsigned pos = 2;
    while (p < end && pos < COLS - 1) prompt[pos++] = glyph(&p, end);
    prompt[pos++] = '_';
    while (pos < COLS) prompt[pos++] = 0;
    paint(SCREEN_TITLE_H + LINES * HEIGHT, prompt, 20, 1);
}
