#include <assert.h>
#include <string.h>
#include "graphics/console.h"

static struct mono_frame lcd;
static unsigned painted;

static struct ink seen[SCREEN_H];
static void capture(unsigned y, unsigned count, const uint8_t rows[][SCREEN_W / 8], struct ink colors)
{
    assert(y + count <= SCREEN_H);
    for (unsigned i = y; i < y + count; ++i) seen[i] = colors;
    memcpy(lcd.rows + y, rows, count * sizeof rows[0]);
    painted += count;
}

int main(void)
{
    screen_start(capture);
    screen_flush("", 0);
    assert(painted == 135);
    struct mono_frame blank = lcd;
    painted = 0;
    screen_flush("Привет", 12);
    assert(painted == 20 && memcmp(&lcd, &blank, sizeof lcd));
    struct mono_frame draft = lcd;
    screen_mode(1, 0);
    assert(memcmp(&lcd, &draft, sizeof lcd));
    screen_mode(0, 0);
    screen_flush("Привет", 12);
    assert(!memcmp(&lcd, &draft, sizeof lcd));
    const uint8_t partial[] = {0xd0};
    screen_flush((const char *)partial, 1);
    screen_command("echo Привет");
    screen_output("Привет\r\n");
    screen_flush("", 0);
    uint8_t russian[10][30];
    memcpy(russian, lcd.rows + 25, sizeof russian);
    assert(memcmp(russian, blank.rows + 25, sizeof russian));
    for (int i = 0; i < 8; ++i) screen_output("??????\n");
    screen_flush("", 0);
    assert(!memcmp(russian, lcd.rows + 15, sizeof russian));
    assert(memcmp(russian, lcd.rows + 25, sizeof russian));
    screen_output("\033[2J\033[H");
    screen_flush("", 0);
    assert(!memcmp(&lcd, &blank, sizeof lcd));
    for (unsigned i = 0; i < 16; ++i) {
        painted = 0;
        screen_color(i);
        screen_flush("", 0);
        assert(painted == SCREEN_H);
        assert(seen[0].text == seen[15].text);
        assert(seen[15].text != seen[15].background);
        assert(seen[15].text == seen[134].text);
        if (!i) assert(!seen[15].text && seen[15].background == 0xffff);
    }
    assert(seen[15].text == 0xffff && !seen[15].background);
    screen_mode(0, 1);
    screen_color(10);
    screen_flush("", 0);
    struct mono_frame ru = lcd;
    screen_mode(1, 1);
    for (unsigned y = 0; y < SCREEN_H; ++y)
        assert(seen[y].text == 0x57ea && seen[y].background == 0);
    screen_mode(0, 1);
    screen_flush("", 0);
    assert(!memcmp(&ru, &lcd, sizeof ru));
    assert(memcmp(ru.rows, blank.rows, 15 * sizeof ru.rows[0]));
    struct studio_frame app = {.rows = {[7] = "A"}, .color = 0x0015};
    painted = 0;
    screen_studio(&app);
    assert(painted == SCREEN_H);
    for (unsigned y = 0; y < SCREEN_H; ++y) {
        assert(seen[y].background == 0x0015 && seen[y].text == 0xffff);
        if (y < 7 * 16 || y >= 8 * 16) {
            static const uint8_t empty[SCREEN_W / 8];
            assert(!memcmp(lcd.rows[y], empty, sizeof empty));
        }
    }
    assert(lcd.rows[117][0]);
    screen_restore();
    screen_flush("", 0);
    assert(!memcmp(&ru, &lcd, sizeof ru));
}
