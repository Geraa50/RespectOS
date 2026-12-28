#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "runtime/package.h"

static int cmd(const char *command, const char *args)
{
    struct frame_result result;
    return package_command(command, args, &result);
}

static int install(const char *path, const char *id)
{
    static const char hex[] = "0123456789abcdef";
    uint8_t data[4097];
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 0; }
    size_t n = fread(data, 1, sizeof data, f);
    int ok = !ferror(f);
    fclose(f);
    if (!ok || n > 4096) return 0;
    assert(cmd("begin", ""));
    for (size_t i = 0; i < n;) {
        char chunk[113];
        unsigned j = 0;
        for (; i < n && j < sizeof chunk - 1; ++i) {
            chunk[j++] = hex[data[i] >> 4];
            chunk[j++] = hex[data[i] & 15];
        }
        chunk[j] = 0;
        assert(cmd("chunk", chunk));
    }
    return cmd("install", id);
}

static void no_leak(void)
{
    struct vm_usage u = vm_usage();
    assert(!u.live && !u.blocks && !u.reclaimed);
}

static void counter(void)
{
    struct studio_frame frame;
    assert(studio_open("counter", &frame));
    assert(frame.serial == 1 && frame.color == 0x0015 && !strcmp(frame.rows[0], "Counter"));
    assert(!strcmp(frame.rows[1], "0"));
    assert(!cmd("begin", ""));
    assert(!studio_open("counter", &frame));
    assert(studio_key_event('-') && !strcmp(frame.rows[1], "-1"));
    assert(studio_key_event('+') && studio_key_event('+') && !strcmp(frame.rows[1], "1"));
    assert(studio_key_event('x') && frame.serial == 4);
    assert(studio_key_event('r') && !strcmp(frame.rows[1], "0"));
    assert(!studio_key_event('q') && studio_close());
    no_leak();
}

static unsigned dice_frame(const struct studio_frame *frame, unsigned serial,
                           unsigned rolls)
{
    static const uint16_t colors[] = {0x4000, 0x0220, 0x0010, 0x4010, 0x0210, 0x4200};
    char count[16];
    snprintf(count, sizeof count, "%u", rolls);
    assert(frame->serial == serial && !strcmp(frame->rows[0], "DICE"));
    const char *face = frame->rows[2];
    assert(face[0] >= '1' && face[0] <= '6' && face[1] == '\0');
    unsigned index = face[0] - '1';
    assert(frame->color == colors[index]);
    assert(!strcmp(frame->rows[4], "Rolls:") && !strcmp(frame->rows[5], count));
    return index;
}

static int dice(const char *path)
{
    struct studio_frame frame;
    if (!install(path, "dice") || !studio_open("dice", &frame)) {
        fputs("Expected a runnable SDK 0.3 dice HYPE\n", stderr);
        return 1;
    }
    unsigned face = dice_frame(&frame, 1, 0);
    unsigned seen = 0;
    for (unsigned roll = 1; roll <= 100; ++roll) {
        assert(studio_key_event(' '));
        face = dice_frame(&frame, roll + 1, roll);
        seen |= 1u << face;
    }
    assert(seen == 0x3f);
    assert(studio_key_event('r'));
    assert(dice_frame(&frame, 102, 0) == face);
    assert(studio_close());
    assert(!studio_key_event(' ') && !studio_close());
    no_leak();
    puts("OK SDK 0.3 dice: DICE, 100 rolls, all 6 faces/colors, counter reset, stop");
    return 0;
}

int main(int argc, char **argv)
{
    vm_init();
    if (argc == 3 && !strcmp(argv[1], "dice")) return dice(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "check")) {
        struct studio_frame frame;
        if (!install(argv[2], "")) { fputs("Rejected HYPE\n", stderr); return 1; }
        const struct studio_app *app = package_studio_info(0);
        if (!app || !studio_open(app->id, &frame) || !studio_key_event('+') ||
            !studio_key_event('-') || !studio_key_event('r') || !studio_close()) {
            fputs("Expected a runnable SDK 0.3 HYPE\n", stderr);
            return 1;
        }
        printf("OK SDK 0.3: %s (%u Wasm bytes)\n", app->id, app->info.bytes);
        no_leak();
        return 0;
    }
    assert(argc >= 7 && !strcmp(argv[1], "suite"));
    const char *other = argv[4];
    struct studio_frame frame;
    assert(!studio_open("counter", &frame));
    assert(!install(argv[2], "wrong"));
    assert(install(argv[2], "counter"));
    const struct installed_app old = package_studio_info(0)->info;
    counter();
    assert(install(argv[3], other));
    assert(!strcmp(package_studio_info(1)->id, other));
    assert(studio_open(other, &frame));
    assert(!strcmp(frame.rows[0], " !~ABCDEF0123456789xyz!?"));
    assert(!strcmp(frame.rows[7], "-2147483648"));
    assert(!studio_key_event('x') && !studio_close());
    no_leak();
    for (int i = 6; i < argc; ++i) {
        if (install(argv[i], "")) { fprintf(stderr, "Accepted %s\n", argv[i]); return 1; }
        assert(!memcmp(package_studio_info(0)->info.digest, old.digest, sizeof old.digest));
        counter();
    }
    /* A valid same-ID update succeeds even with both slots allocated. */
    assert(install(argv[5], "counter"));
    assert(memcmp(package_studio_info(0)->info.digest, old.digest, sizeof old.digest));
    assert(studio_open("counter", &frame) && frame.color == 42 && studio_close());
    assert(studio_open(other, &frame) && !strcmp(frame.rows[7], "-2147483648") && studio_close());
    no_leak();
    puts("S02 Wasm3 suite OK");
    return 0;
}
