#include <assert.h>
#include <string.h>
#include "graphics/console.h"

static struct mono_frame lcd;
static unsigned painted;

static void capture(unsigned y, unsigned count, const uint8_t rows[][SCREEN_W / 8])
{
    assert(y + count <= SCREEN_H);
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
}
