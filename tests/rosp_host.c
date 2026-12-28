#define _POSIX_C_SOURCE 200809L
#include "kernel/studio_s01.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static struct studio_s01 studio;

static unsigned usb_packet(const char *text, unsigned length)
{
    ssize_t n = write(STDOUT_FILENO, text, length);
    return n > 0 ? (unsigned)n : 0;
}

static void text(const char *line) { studio_text(&studio, line); }
static void info(unsigned page) { (void)page; text("RespectOS host S01"); }

static int pair(void *ctx, const char *code)
{
    (void)ctx;
    return fprintf(stderr, "LCD PAIR %s\n", code ? code : "CLEAR") > 0 && !fflush(stderr);
}

static int show(void *ctx, const char *reply)
{
    (void)ctx;
    return fprintf(stderr, "LCD SHOW %s\n", reply) > 0 && !fflush(stderr);
}

static void notice(void *ctx, const char *msg)
{
    (void)ctx;
    text("\r\nERR "); text(msg); text("\r\n");
}

static uint32_t milliseconds(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) exit(1);
    return (uint32_t)t.tv_sec * 1000u + t.tv_nsec / 1000000u;
}

static void usb(struct input_state *input, uint8_t c)
{
    if (rosp_usb(&studio.rosp, c, studio.now)) return;
    if (c == 0x1e) text("CardKB2: 0x5F ACK\r\n");
    else studio_key(&studio, input, STUDIO_USB, c, 0);
}

int main(int argc, char **argv)
{
    int card = -1;
    if (argc == 3 && !strcmp(argv[1], "--card-fd")) {
        char *end;
        long n = strtol(argv[2], &end, 10);
        if (*end || n < 3 || n > INT_MAX || fcntl((int)n, F_GETFD) < 0) return 2;
        card = (int)n;
    } else if (argc != 1) {
        fputs("Usage: rosp-host [--card-fd N] (USB stdin/stdout, LCD stderr)\n", stderr);
        return 2;
    }
    int flags = fcntl(STDOUT_FILENO, F_GETFL);
    if (flags < 0 || fcntl(STDOUT_FILENO, F_SETFL, flags | O_NONBLOCK) < 0) return 2;

    struct terminal term = {.write = text, .info = info};
    struct input_state input = {0};
    struct pollfd fds[] = {{STDIN_FILENO, POLLIN, 0}, {card, POLLIN, 0}, {STDOUT_FILENO, 0, 0}};
    studio_init(&studio, &term, (struct rosp_io){.pair = pair, .show = show, .notice = notice});
    studio_tick(&studio, milliseconds());
    text("RespectOS host S01\r\n> ");
    for (;;) {
        studio_tick(&studio, milliseconds());
        int pending = studio.head != studio.tail || studio.terminate_frame;
        if (fds[0].fd < 0 && fds[1].fd < 0 && !pending) return 0;
        fds[2].events = pending ? POLLOUT : 0;
        int n = poll(fds, 3, 10);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || fds[2].revents & (POLLERR | POLLHUP | POLLNVAL)) return 1;
        studio_tick(&studio, milliseconds());
        if (fds[2].revents & POLLOUT) studio_pump(&studio, usb_packet);
        for (unsigned i = 0; i < 2; ++i) {
            if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL))) continue;
            /* Alternate between sources; keep their bytes out of each other's parser. */
            uint8_t c;
            ssize_t count = read(fds[i].fd, &c, 1);
            if (count < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            if (count <= 0) fds[i].fd = -1;
            else if (!i) usb(&input, c);
            else if (cardkb2_key(c)) studio_key(&studio, &input, STUDIO_CARD, c, 0);
        }
    }
}
